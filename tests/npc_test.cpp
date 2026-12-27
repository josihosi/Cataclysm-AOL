#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "activity_item_handling.h"
#include "activity_type.h"
#include "avatar.h"
#include "bandit_camp_population.h"
#include "bandit_live_world.h"
#include "bandit_live_world_probe.h"
#include "avatar_action.h"
#include "basecamp.h"
#include "behavior.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "character_attire.h"
#include "character_id.h"
#include "character_oracle.h"
#include "clzones.h"
#include "common_types.h"
#include "construction.h"
#include "coordinates.h"
#include "craft_reservation.h"
#include "creature.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "damage.h"
#include "debug.h"
#include "do_turn.h"
#include "effect.h"
#include "worldfactory.h"
#include "dialogue_chatbin.h"
#include "enums.h"
#include "faction.h"
#include "field.h"
#include "field_type.h"
#include "fire.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "item.h"
#include "item_group.h"
#include "item_location.h"
#include "item_uid.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "list.h" // IWYU pragma: keep
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "mapbuffer.h"
#include "mapdata.h"
#include "mapgen.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "map_selector.h"
#include "memory_fast.h"
#include "messages.h"
#include "iexamine.h"
#include "monster.h"
#include "mtype.h"
#include "mission_companion.h"
#include "npc.h"
#include "npc_arbitration.h"
#include "npctrade.h"
#include "npc_class.h"
#include "npc_home_body.h"
#include "npc_lab_trace.h"
#include "npc_turn_helpers.h"
#include "npc_trip.h"
#include "npctalk.h"
#include "omdata.h"
#include "options_helpers.h"
#include "output.h"
#include "sounds.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "pathfinding.h"
#include "pocket_type.h"
#include "pimpl.h"

std::map<character_id, std::pair<tripoint_abs_ms, tripoint_abs_ms>>
        live_bandit_homeward_boundary_steps_for_test();
#include "player_activity.h"
#include "player_helpers.h"
#include "point.h"
#include "ranged.h"
#include "raid_decision_trace.h"
#include "rng.h"
#include "scout_observation.h"
#include "ret_val.h"
#include "sounds.h"
#include "stomach.h"
#include "string_formatter.h"
#include "talker.h"
#include "test_data.h"
#include "text_snippets.h"
#include "tileray.h"
#include "translation.h"
#include "type_id.h"
#include "units.h"
#include "value_ptr.h"
#include "veh_appliance.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "viewer.h"
#include "visitable.h"
#include "vpart_position.h"
#include "vpart_range.h"
#include "weather.h"

enum npc_action : int;

static const activity_id ACT_BUILD( "ACT_BUILD" );
static const activity_id ACT_CAMP_MEAL( "ACT_CAMP_MEAL" );
static const activity_id ACT_CHOP_PLANKS( "ACT_CHOP_PLANKS" );
static const activity_id ACT_CLOSE_TILE( "ACT_CLOSE_TILE" );
static const activity_id ACT_CONSUME( "ACT_CONSUME" );
static const activity_id ACT_FORAGE( "ACT_FORAGE" );
static const activity_id ACT_HARVEST( "ACT_HARVEST" );
static const activity_id ACT_MOVE_LOOT( "ACT_MOVE_LOOT" );
static const activity_id ACT_MULTIPLE_CHOP_PLANKS( "ACT_MULTIPLE_CHOP_PLANKS" );
static const activity_id ACT_MULTIPLE_CONSTRUCTION( "ACT_MULTIPLE_CONSTRUCTION" );
static const activity_id ACT_START_FIRE( "ACT_START_FIRE" );

static const construction_str_id construction_constr_wall_half( "constr_wall_half" );

static const efftype_id effect_bleed( "bleed" );
static const efftype_id effect_bouldering( "bouldering" );
static const efftype_id effect_catch_up( "catch_up" );
static const efftype_id effect_lying_down( "lying_down" );
static const efftype_id effect_meth( "meth" );
static const efftype_id effect_narcosis( "narcosis" );
static const efftype_id effect_npc_fire_bad( "npc_fire_bad" );
static const efftype_id effect_npc_run_away( "npc_run_away" );
static const efftype_id effect_npc_suspend( "npc_suspend" );
static const efftype_id effect_sleep( "sleep" );
static const efftype_id effect_wet( "wet" );

static const faction_id faction_debuggers( "debuggers" );
static const faction_id faction_robofac( "robofac" );
static const faction_id faction_tacoma_commune( "tacoma_commune" );
static const faction_id faction_your_followers( "your_followers" );

static const flag_id json_flag_FILTHY( "FILTHY" );
static const flag_id json_flag_FIREWOOD( "FIREWOOD" );
static const flag_id json_flag_REQUIRES_TINDER( "REQUIRES_TINDER" );
static const flag_id json_flag_TINDER( "TINDER" );
static const flag_id json_flag_UNBREAKABLE( "UNBREAKABLE" );

static const furn_str_id furn_f_bed( "f_bed" );
static const furn_str_id furn_f_brazier( "f_brazier" );
static const furn_str_id furn_f_chair( "f_chair" );
static const furn_str_id furn_f_clay_oven( "f_clay_oven" );
static const furn_str_id furn_f_fireplace( "f_fireplace" );
static const furn_str_id furn_f_firering( "f_firering" );
static const furn_str_id furn_f_gas_oven( "f_gas_oven" );
static const furn_str_id furn_f_kiln_empty( "f_kiln_empty" );
static const furn_str_id furn_f_locker( "f_locker" );
static const furn_str_id furn_f_makeshift_bed( "f_makeshift_bed" );
static const furn_str_id furn_f_makeshift_brazier( "f_makeshift_brazier" );
static const furn_str_id furn_f_table( "f_table" );

static const item_group_id Item_spawn_data_SUS_trash_forest_manmade( "SUS_trash_forest_manmade" );
static const item_group_id Item_spawn_data_test_NPC_guns( "test_NPC_guns" );
static const item_group_id Item_spawn_data_test_bottle_water( "test_bottle_water" );

static const itype_id itype_2x4( "2x4" );
static const itype_id itype_M24( "M24" );
static const itype_id itype_apron_leather( "apron_leather" );
static const itype_id itype_arm_splint( "arm_splint" );
static const itype_id itype_ash( "ash" );
static const itype_id itype_ax( "ax" );
static const itype_id itype_backpack( "backpack" );
static const itype_id itype_bat( "bat" );
static const itype_id itype_bottle_glass( "bottle_glass" );
static const itype_id itype_bottle_plastic( "bottle_plastic" );
static const itype_id itype_bow_saw( "bow_saw" );
static const itype_id itype_crackers( "crackers" );
static const itype_id itype_cudgel( "cudgel" );
static const itype_id itype_debug_backpack( "debug_backpack" );
static const itype_id itype_flint_steel( "flint_steel" );
static const itype_id itype_hammer( "hammer" );
static const itype_id itype_honeycomb( "honeycomb" );
static const itype_id itype_leather_belt( "leather_belt" );
static const itype_id itype_leaves( "leaves" );
static const itype_id itype_lighter( "lighter" );
static const itype_id itype_log( "log" );
static const itype_id itype_marloss_berry( "marloss_berry" );
static const itype_id itype_marloss_gel( "marloss_gel" );
static const itype_id itype_meat( "meat" );
static const itype_id itype_meat_cooked( "meat_cooked" );
static const itype_id itype_meat_tainted( "meat_tainted" );
static const itype_id itype_mutagen( "mutagen" );
static const itype_id itype_orange( "orange" );
static const itype_id itype_paper( "paper" );
static const itype_id itype_rock( "rock" );
static const itype_id itype_sandwich_cheese_grilled( "sandwich_cheese_grilled" );
static const itype_id itype_space_cake( "space_cake" );
static const itype_id itype_sweater( "sweater" );
static const itype_id itype_water_clean( "water_clean" );

static const mtype_id mon_zombie_hulk( "mon_zombie_hulk" );

static const npc_class_id NC_ROBOFAC_INTERCOM_DAY( "NC_ROBOFAC_INTERCOM_DAY" );
static const npc_class_id NC_ROBOFAC_INTERCOM_NIGHT( "NC_ROBOFAC_INTERCOM_NIGHT" );
static const npc_class_id NC_ROBOFAC_INTERCOM_SUPPLY( "NC_ROBOFAC_INTERCOM_SUPPLY" );
static const npc_class_id test_shop_class( "test_shop_class" );

static const recipe_id recipe_cudgel_simple( "cudgel_simple" );

static const skill_id skill_fabrication( "fabrication" );

static const string_id<behavior::node_t> behavior_node_t_npc_decision( "npc_decision" );

static const ter_str_id ter_t_concrete( "t_concrete" );
static const ter_str_id ter_t_concrete_wall( "t_concrete_wall" );
static const ter_str_id ter_t_door_c( "t_door_c" );
static const ter_str_id ter_t_door_o( "t_door_o" );
static const ter_str_id ter_t_floor( "t_floor" );
static const ter_str_id ter_t_ponywall( "t_ponywall" );
static const ter_str_id ter_t_swater_sh( "t_swater_sh" );
static const ter_str_id ter_t_tree_apple( "t_tree_apple" );
static const ter_str_id ter_t_tree_birch( "t_tree_birch" );
static const ter_str_id ter_t_tree_dead( "t_tree_dead" );
static const ter_str_id ter_t_tree_pine( "t_tree_pine" );
static const ter_str_id ter_t_tree_walnut( "t_tree_walnut" );
static const ter_str_id ter_t_underbrush( "t_underbrush" );
static const ter_str_id ter_t_wall( "t_wall" );
static const ter_str_id ter_t_wall_glass( "t_wall_glass" );
static const ter_str_id ter_t_water_dispenser( "t_water_dispenser" );
static const ter_str_id ter_t_water_sh( "t_water_sh" );

static const trait_id trait_DEBUG_CNF( "DEBUG_CNF" );
static const trait_id trait_IGNORE_SOUND( "IGNORE_SOUND" );
static const trait_id trait_DEBUG_CLAIRVOYANCE( "DEBUG_CLAIRVOYANCE" );
static const trait_id trait_INTERCOM_OPERATOR( "INTERCOM_OPERATOR" );
static const trait_id trait_RETURN_TO_START_POS( "RETURN_TO_START_POS" );
static const trait_id trait_SAPROPHAGE( "SAPROPHAGE" );
static const trait_id trait_SAPROVORE( "SAPROVORE" );
static const trait_id trait_SEESLEEP( "SEESLEEP" );
static const trait_id trait_TRADE_BACKEND( "TRADE_BACKEND" );
static const trait_id trait_VEGETARIAN( "VEGETARIAN" );
static const trait_id trait_WEB_WEAVER( "WEB_WEAVER" );

static const trap_str_id tr_firewood_source( "tr_firewood_source" );

static const vpart_id vpart_cargo_lock( "cargo_lock" );
static const vpart_id vpart_frame( "frame" );
static const vpart_id vpart_ap_ground_solar_panel( "ap_ground_solar_panel" );
static const vpart_id vpart_ap_test_standing_lamp( "ap_test_standing_lamp" );
static const vpart_id vpart_ap_water_wheel( "ap_water_wheel" );
static const vpart_id vpart_ap_wind_turbine( "ap_wind_turbine" );
static const vpart_id vpart_seat( "seat" );
static const vpart_id vpart_trunk_floor( "trunk_floor" );

static const vproto_id vehicle_prototype_none( "none" );
static const vproto_id vehicle_prototype_test_rv( "test_rv" );
static const vproto_id vehicle_prototype_test_shopping_cart( "test_shopping_cart" );

static const weather_type_id weather_clear( "clear" );
static const weather_type_id weather_rainstorm( "rainstorm" );

static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );
static const zone_type_id zone_type_CONSTRUCTION_BLUEPRINT( "CONSTRUCTION_BLUEPRINT" );
static const zone_type_id zone_type_LOOT_WOOD( "LOOT_WOOD" );
static const zone_type_id zone_type_NO_NPC_PICKUP( "NO_NPC_PICKUP" );
static const zone_type_id zone_type_NPC_NO_GO( "NPC_NO_GO" );
static const zone_type_id zone_type_SOURCE_FIREWOOD( "SOURCE_FIREWOOD" );

static void on_load_test( npc &who, const time_duration &from, const time_duration &to )
{
    calendar::turn = calendar::turn_zero + from;
    who.on_unload();
    calendar::turn = calendar::turn_zero + to;
    who.on_load( &get_map() );
}

static void test_needs( const npc &who, const numeric_interval<int> &hunger,
                        const numeric_interval<int> &thirst,
                        const numeric_interval<int> &sleepiness )
{
    CHECK( who.get_hunger() <= hunger.max );
    CHECK( who.get_hunger() >= hunger.min );
    CHECK( who.get_thirst() <= thirst.max );
    CHECK( who.get_thirst() >= thirst.min );
    CHECK( who.get_sleepiness() <= sleepiness.max );
    CHECK( who.get_sleepiness() >= sleepiness.min );
}

static npc create_model()
{
    npc model_npc;
    model_npc.normalize();
    model_npc.randomize( npc_class_id::NULL_ID() );
    for( const trait_id &tr : model_npc.get_mutations() ) {
        model_npc.unset_mutation( tr );
    }
    model_npc.set_hunger( 0 );
    model_npc.set_thirst( 0 );
    model_npc.set_sleepiness( 0 );
    model_npc.remove_effect( effect_sleep );
    // An ugly hack to prevent NPC falling asleep during testing due to massive sleepiness
    model_npc.set_mutation( trait_WEB_WEAVER );

    return model_npc;
}

static std::string get_list_of_npcs( const std::string &title )
{

    std::ostringstream npc_list;
    npc_list << title << ":\n";
    for( const npc &n : g->all_npcs() ) {
        npc_list << "  " << &n << ": " << n.name << '\n';
    }
    return npc_list.str();
}

static std::string get_list_of_monsters( const std::string &title )
{
    std::ostringstream mon_list;
    mon_list << title << ":\n";
    for( const shared_ptr_fast<monster> &m : get_creature_tracker().get_monsters_list() ) {
        mon_list << "  " << m.get() << ": " << m->name() << '\n';
    }
    return mon_list.str();
}

// runs a started meal or drink to its end, as game turns would
static void finish_meal( npc &guy )
{
    REQUIRE( guy.is_eating() );
    for( int turn = 0; turn < 300 && guy.activity; ++turn ) {
        guy.set_moves( 100 );
        guy.activity.do_turn( guy );
    }
    REQUIRE_FALSE( guy.activity );
}

TEST_CASE( "on_load-sane-values", "[.]" )
{
    override_option needs_enabled( "NO_NPC_FOOD", "false" );
    SECTION( "Awake for 10 minutes, gaining hunger/thirst/sleepiness" ) {
        npc test_npc = create_model();
        const int five_min_ticks = 2;
        on_load_test( test_npc, 0_turns, 5_minutes * five_min_ticks );
        const int margin = 2;

        const numeric_interval<int> hunger( five_min_ticks / 4, margin, margin );
        const numeric_interval<int> thirst( five_min_ticks / 4, margin, margin );
        const numeric_interval<int> sleepiness( five_min_ticks, margin, margin );

        test_needs( test_npc, hunger, thirst, sleepiness );
    }

    SECTION( "Awake for 2 days, gaining hunger/thirst/sleepiness" ) {
        npc test_npc = create_model();
        const needs_rates rates = test_npc.calc_needs_rates();
        const double five_min_ticks = 2_days / 5_minutes;
        on_load_test( test_npc, 0_turns, 5_minutes * five_min_ticks );

        const int margin = 20;
        // Native stomach hunger is nonlinear: an empty stomach/gut with
        // depleted stores reaches 300. Awake thirst uses the configured rate,
        // rather than the historical quarter-rate NPC assumption.
        const numeric_interval<int> hunger( 300, margin, margin );
        const numeric_interval<int> thirst( five_min_ticks * rates.thirst, margin, margin );
        const numeric_interval<int> sleepiness( five_min_ticks, margin, margin );

        test_needs( test_npc, hunger, thirst, sleepiness );
    }

    SECTION( "Sleeping for 6 hours, gaining hunger/thirst (not testing sleepiness due to lack of effects processing)" ) {
        npc test_npc = create_model();
        test_npc.add_effect( effect_sleep, 6_hours );
        test_npc.set_sleepiness( 1000 );
        const double five_min_ticks = 6_hours / 5_minutes;
        /*
        // sleepiness regeneration starts at 1 per 5min, but linearly increases to 2 per 5min at 2 hours or more
        const int expected_sleepiness_change =
            ((1.0f + 2.0f) / 2.0f * 2_hours / 5_minutes ) +
            (2.0f * (6_hours - 2_hours) / 5_minutes);
        */
        on_load_test( test_npc, 0_turns, 5_minutes * five_min_ticks );

        const int margin = 10;
        const numeric_interval<int> hunger( five_min_ticks / 8, margin, margin );
        const numeric_interval<int> thirst( five_min_ticks / 8, margin, margin );
        const numeric_interval<int> sleepiness( test_npc.get_sleepiness(), 0, 0 );

        test_needs( test_npc, hunger, thirst, sleepiness );
    }
}

TEST_CASE( "on_load-similar-to-per-turn", "[.]" )
{
    SECTION( "Awake for 10 minutes, gaining hunger/thirst/sleepiness" ) {
        npc on_load_npc = create_model();
        npc iterated_npc = create_model();
        const int five_min_ticks = 2;
        on_load_test( on_load_npc, 0_turns, 5_minutes * five_min_ticks );
        for( time_duration turn = 0_turns; turn < 5_minutes * five_min_ticks; turn += 1_turns ) {
            iterated_npc.update_body( calendar::turn_zero + turn,
                                      calendar::turn_zero + turn + 1_turns );
        }

        const int margin = 2;
        const numeric_interval<int> hunger( iterated_npc.get_hunger(), margin, margin );
        const numeric_interval<int> thirst( iterated_npc.get_thirst(), margin, margin );
        const numeric_interval<int> sleepiness( iterated_npc.get_sleepiness(), margin, margin );

        test_needs( on_load_npc, hunger, thirst, sleepiness );
    }

    SECTION( "Awake for 6 hours, gaining hunger/thirst/sleepiness" ) {
        npc on_load_npc = create_model();
        npc iterated_npc = create_model();
        const double five_min_ticks = 6_hours / 5_minutes;
        on_load_test( on_load_npc, 0_turns, 5_minutes * five_min_ticks );
        for( time_duration turn = 0_turns; turn < 5_minutes * five_min_ticks; turn += 1_turns ) {
            iterated_npc.update_body( calendar::turn_zero + turn,
                                      calendar::turn_zero + turn + 1_turns );
        }

        const int margin = 10;
        const numeric_interval<int> hunger( iterated_npc.get_hunger(), margin, margin );
        const numeric_interval<int> thirst( iterated_npc.get_thirst(), margin, margin );
        const numeric_interval<int> sleepiness( iterated_npc.get_sleepiness(), margin, margin );

        test_needs( on_load_npc, hunger, thirst, sleepiness );
    }
}

TEST_CASE( "native needs remain continuous through unloading and persisted body catchup",
           "[npc][npc_needs_continuity_067]" )
{
    override_option needs_enabled( "NO_NPC_FOOD", "false" );
    override_option thirst_rate( "PLAYER_THIRST_RATE", "1" );
    const auto original_turn = calendar::turn;
    on_out_of_scope restore_time( [original_turn]() {
        calendar::turn = original_turn;
    } );
    const time_duration elapsed = GENERATE( 10_minutes, 6_hours, 2_days );
    calendar::turn = calendar::turn_zero;
    npc active = create_model();
    // These standalone models have no previous overmap registration to move.
    active.spawn_at_precise( get_player_character().pos_abs() + point( 5, 5 ) );
    active.on_unload();
    std::ostringstream saved;
    JsonOut output( saved );
    active.serialize( output );
    npc inactive;
    JsonValue saved_body = json_loader::from_string( saved.str() );
    inactive.deserialize( saved_body.get_object() );
    const auto initial_id = active.getID();
    REQUIRE( inactive.getID() == initial_id );

    for( time_duration turn = 1_turns; turn <= elapsed; turn += 1_turns ) {
        calendar::turn = calendar::turn_zero + turn;
        active.npc_update_body();
    }
    inactive.on_load( &get_map() );
    INFO( "elapsed=" << to_minutes<int>( elapsed ) << " active hunger=" << active.get_hunger()
          << " inactive hunger=" << inactive.get_hunger() << " active thirst=" << active.get_thirst()
          << " inactive thirst=" << inactive.get_thirst() );
    std::cout << "R067_NEEDS elapsed=" << to_minutes<int>( elapsed )
              << " active_hunger=" << active.get_hunger() << " inactive_hunger=" << inactive.get_hunger()
              << " active_thirst=" << active.get_thirst() << " inactive_thirst=" << inactive.get_thirst()
              << " active_sleepiness=" << active.get_sleepiness()
              << " inactive_sleepiness=" << inactive.get_sleepiness() << std::endl;
    test_needs( inactive, numeric_interval<int>( active.get_hunger(), 20, 20 ),
                numeric_interval<int>( active.get_thirst(), 20, 20 ),
                numeric_interval<int>( active.get_sleepiness(), 20, 20 ) );
    CHECK( inactive.get_hp() == active.get_hp() );
    CHECK( inactive.getID() == initial_id );
    CHECK_FALSE( inactive.is_dead() );

    const auto hunger = inactive.get_hunger();
    const auto thirst = inactive.get_thirst();
    const auto sleepiness = inactive.get_sleepiness();
    saved.str( "" );
    JsonOut repeated_output( saved );
    inactive.serialize( repeated_output );
    npc reloaded;
    JsonValue repeated_body = json_loader::from_string( saved.str() );
    reloaded.deserialize( repeated_body.get_object() );
    reloaded.on_load( &get_map() );
    CHECK( reloaded.get_hunger() == hunger );
    CHECK( reloaded.get_thirst() == thirst );
    CHECK( reloaded.get_sleepiness() == sleepiness );
    CHECK( reloaded.getID() == initial_id );
    CHECK( reloaded.get_hp() == inactive.get_hp() );
}

TEST_CASE( "NPC reload accounts six pending body seconds once without recounting its calendar age",
           "[npc][npc_activity_elapsed]" )
{
    const time_point old_turn = calendar::turn;
    on_out_of_scope restore_time( [old_turn]() {
        calendar::turn = old_turn;
    } );
    override_option needs_enabled( "NO_NPC_FOOD", "false" );
    const bool sleeping = GENERATE( false, true );
    const int prior_events = GENERATE( 13, 21027701 );
    const bool through_reload = GENERATE( false, true );
    CAPTURE( sleeping, prior_events, through_reload );
    calendar::turn = calendar::turn_zero + 5256940_turns;
    npc initial_body = create_model();
    initial_body.spawn_at_precise( get_player_character().pos_abs() + point( 5, 5 ) );
    if( sleeping ) {
        initial_body.add_effect( effect_sleep, 10_minutes );
        initial_body.set_sleepiness( 1000 );
    }
    initial_body.add_effect( efftype_id( "stunned" ), 10_minutes );
    // The large history is the actual saved pre-reload accounting premise.
    // Load it through the native tracker format; do not repair or reset it.
    const std::string history = string_format(
                                    R"({"current_activity":1.0,"accumulated_activity":%d,
"previous_activity":152445728.0,"previous_turn_activity":1.0,"current_turn":0,
"activity_reset":false,"num_events":%d,"tracker":0,"intake":0,"low_activity_ticks":0.0})",
                                    prior_events - 1, prior_events );
    JsonValue history_value = json_loader::from_string( history );
    initial_body.activity_history.deserialize( history_value.get_object() );
    initial_body.on_unload();
    std::ostringstream pending;
    { JsonOut out( pending ); initial_body.serialize( out ); }
    npc pending_reload;
    JsonValue pending_value = json_loader::from_string( pending.str() );
    pending_reload.deserialize( pending_value.get_object() );
    npc &body = through_reload ? pending_reload : initial_body;
    const character_id id = body.getID();
    const int hp = body.get_hp();
    const auto position = body.pos_abs();
    calendar::turn += 6_turns;
    if( through_reload ) {
        body.on_load( &get_map() );
    } else {
        REQUIRE( body.catch_up_body() == 6_turns );
    }
    CHECK( body.get_effect_dur( efftype_id( "stunned" ) ) == 594_turns );
    CHECK( body.getID() == id );
    CHECK( body.get_hp() == hp );
    CHECK( body.pos_abs() == position );
    const auto history_bytes = []( const npc & who ) {
        std::ostringstream bytes;
        JsonOut out( bytes );
        who.activity_history.serialize( out );
        return bytes.str();
    };
    const std::string after = history_bytes( body );
    JsonValue after_value = json_loader::from_string( after );
    const JsonObject after_history = after_value.get_object();
    after_history.allow_omitted_members();
    CHECK( after_history.get_int( "num_events" ) == prior_events + 6 );
    CHECK( after_history.get_int( "current_turn" ) == 0 );
    if( prior_events == 13 ) {
        const float base = sleeping ? SLEEP_EXERCISE : NO_EXERCISE;
        // Sleeping uses a non-binary-exact float; event counts stay exact.
        CHECK( after_history.get_float( "accumulated_activity" ) == Approx( 13.0f + 5 * base ) );
    }
    CHECK( body.catch_up_body() == 0_turns );
    CHECK( history_bytes( body ) == after );
    std::ostringstream saved;
    { JsonOut out( saved ); body.serialize( out ); }
    npc reloaded;
    JsonValue value = json_loader::from_string( saved.str() );
    reloaded.deserialize( value.get_object() );
    reloaded.on_load( &get_map() );
    CHECK( history_bytes( reloaded ) == after );
    CHECK( reloaded.get_effect_dur( efftype_id( "stunned" ) ) == 594_turns );
    CHECK( reloaded.getID() == id );
    CHECK( reloaded.get_hp() == hp );
    CHECK( reloaded.pos_abs() == position );
    CHECK( reloaded.catch_up_body() == 0_turns );
    CHECK( history_bytes( reloaded ) == after );
}

TEST_CASE( "detailed map entry counter isolates a caller region",
           "[npc][detailed_map_entry_counter]" )
{
    const tripoint_abs_omt location = get_player_character().pos_abs_omt() + point( 2, 0 );
    tinymap outside;
    tinymap inside;
    detailed_map_entry_counts counts;
    scoped_detailed_map_entry_counter counter( counts );
    // A legitimate owner in the same measured thread is not the selected caller.
    outside.load( location, false );
    outside.save();
    CHECK( counts.loads == 1 );
    CHECK( counts.saves == 1 );
    CHECK( counts.region_loads == 0 );
    CHECK( counts.region_saves == 0 );
    REQUIRE( MAPBUFFER.lookup_submap_cached( project_to<coords::sm>( location ) ) != nullptr );
    {
        scoped_detailed_map_entry_region region;
        // The second load hits already-loaded world data but remains a map entry.
        inside.load( location, false );
        inside.save();
    }
    CHECK( counts.regions_entered == 1 );
    CHECK( counts.loads == 2 );
    CHECK( counts.saves == 2 );
    CHECK( counts.region_loads == 1 );
    CHECK( counts.region_saves == 1 );
}

TEST_CASE( "offscreen home comfort is an explicit overmap estimate",
           "[npc][home_body_environment]" )
{
    using bandit_live_world::hostile_site_profile;
    const oter_str_id bandit( "bandit_camp_1_north" );
    const oter_str_id cannibal( "cannibal_camp_1_north" );
    const oter_str_id cabin( "bandit_cabin_north" );
    const oter_str_id field( "field" );
    REQUIRE( bandit.is_valid() );
    REQUIRE( cannibal.is_valid() );
    REQUIRE( cabin.is_valid() );
    REQUIRE( field.is_valid() );
    const oter_id bandit_terrain = bandit.id();
    const oter_id cannibal_terrain = cannibal.id();
    const oter_id cabin_terrain = cabin.id();
    const oter_id field_terrain = field.id();
    submap_load_counts counts;
    scoped_submap_load_counter load_counter( counts );
    for( const auto &estimate : {
    estimate_npc_home_body_environment( hostile_site_profile::camp_style, bandit_terrain ),
    estimate_npc_home_body_environment( hostile_site_profile::camp_style, cabin_terrain ),
    estimate_npc_home_body_environment( hostile_site_profile::cannibal_camp, cannibal_terrain ) } ) {
        REQUIRE( estimate );
        CHECK( estimate->sleep_comfort == 5 );
        CHECK( estimate->sleeping_rest_quality == Approx( 0.5f ) );
        CHECK( estimate->sheltered );
        CHECK( estimate->seating );
        CHECK( estimate->terrain_known );
    }
    const auto field_home = estimate_npc_home_body_environment( hostile_site_profile::camp_style,
                            field_terrain );
    REQUIRE( field_home );
    CHECK( field_home->terrain_known );
    CHECK_FALSE( field_home->sheltered );
    CHECK( field_home->sleep_comfort == 5 );
    CHECK( field_home->seating );
    CHECK( estimate_npc_home_body_environment( hostile_site_profile::camp_style,
           cannibal_terrain ) );
    CHECK( estimate_npc_home_body_environment( hostile_site_profile::small_hostile_site,
           field_terrain ) );
    CHECK_FALSE( estimate_npc_home_body_environment( hostile_site_profile::none,
                 bandit_terrain ) );
    CHECK( counts.lookup_calls == 0 );
    CHECK( counts.unserialize_calls == 0 );
    CHECK( counts.deserialize_calls == 0 );
}

TEST_CASE( "pending home death round trips its selected boundary",
           "[npc][home_pending_death]" )
{
    npc body = create_model();
    const character_id id = body.getID();
    npc_home_pending_death pending;
    pending.position = body.pos_abs();
    pending.applied_until = calendar::turn_zero + 123_turns;
    pending.work_end = calendar::turn_zero + 456_turns;
    pending.cause = "effect_kill";
    pending.effect_phase = "selected_after_decay";
    pending.effect = efftype_id( "stunned" );
    pending.effect_bodypart = bodypart_str_id( "torso" ).id();
    pending.next_effect_index = 3;
    pending.pending_removals.push_back( efftype_id( "stunned" ) );
    pending.pending_removal_parts.push_back( bodypart_str_id( "torso" ).id() );
    pending.source = effect_source( &get_player_character() );
    body.pending_home_death = pending;
    std::ostringstream saved;
    { JsonOut out( saved ); body.serialize( out ); }
    npc reloaded;
    JsonValue value = json_loader::from_string( saved.str() );
    reloaded.deserialize( value.get_object() );
    REQUIRE( reloaded.pending_home_death );
    const auto &actual = *reloaded.pending_home_death;
    CHECK( reloaded.getID() == id );
    CHECK( actual.position == pending.position );
    CHECK( actual.applied_until == pending.applied_until );
    CHECK( actual.work_end == pending.work_end );
    CHECK( actual.cause == pending.cause );
    CHECK( actual.effect_phase == pending.effect_phase );
    CHECK( actual.effect == pending.effect );
    CHECK( actual.effect_bodypart == pending.effect_bodypart );
    CHECK( actual.next_effect_index == pending.next_effect_index );
    CHECK( actual.pending_removals == pending.pending_removals );
    CHECK( actual.pending_removal_parts == pending.pending_removal_parts );
    CHECK( actual.source.get_character_id() == pending.source.get_character_id() );
    CHECK_FALSE( reloaded.marked_for_death );
}

TEST_CASE( "native needs preserve simultaneous causes in their selection order",
           "[npc][home_pending_death][physiological_causes]" )
{
    using cause = npc_physiological_death_cause;
    override_option food( "NO_NPC_FOOD", "false" );
    npc body = create_model();
    body.stomach.empty();
    body.guts.empty();
    body.set_stored_kcal( 0 );
    body.set_thirst( 1200 );
    body.set_painkiller( 241 );
    REQUIRE_FALSE( body.is_dead() );
    std::vector<cause> selected;
    npc_home_body_context home{};
    home.physiological_deaths = &selected;
    body.check_needs_extremes( &home );
    CHECK( body.is_dead() );
    REQUIRE( selected == std::vector<cause>{ cause::respiratory_overdose, cause::starvation,
                                           cause::dehydration } );

    npc_home_pending_death pending;
    pending.cause = npc_physiological_death_id( selected.front() );
    for( auto it = std::next( selected.begin() ); it != selected.end(); ++it ) {
        pending.additional_physiological_causes.emplace_back( npc_physiological_death_id( *it ) );
    }
    std::ostringstream saved;
    { JsonOut out( saved ); pending.serialize( out ); }
    npc_home_pending_death restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    CHECK( restored.cause == pending.cause );
    CHECK( restored.additional_physiological_causes == pending.additional_physiological_causes );
    CHECK( restored.has_physiological_causes() );
    std::reverse( restored.additional_physiological_causes.begin(),
                  restored.additional_physiological_causes.end() );
    CHECK_FALSE( restored.has_physiological_causes() );
}

TEST_CASE( "pending home death resolves at the original local tile once",
           "[npc][home_pending_death][local_resolution]" )
{
    const bool prevent = GENERATE( false, true );
    CAPTURE( prevent );
    clear_avatar();
    clear_npcs();
    map &here = get_map();
    const tripoint_bub_ms target = get_avatar().pos_bub() + point( 3, 0 );
    here.ter_set( target, ter_id( "t_floor" ) );
    auto actor = make_shared_fast<npc>();
    actor->normalize();
    actor->load_npc_template( npc_template_id( "test_talker" ) );
    actor->setID( g->assign_npc_id(), true );
    actor->spawn_at_precise( here.get_abs( target ) );
    const auto id = actor->getID();
    const auto name = actor->get_name();
    on_out_of_scope cleanup( [&]() {
        g->remove_npc( id );
        overmap_buffer.remove_npc( id );
        here.i_clear( target );
    } );
    if( prevent ) {
        actor->death_eocs.push_back( effect_on_condition_id( "EOC_event_NPC_DEATH_test" ) );
    }
    item owned( itype_id( "rock" ), calendar::turn );
    owned.set_var( "home_pending_test", "owned" );
    actor->i_add( owned );
    npc_home_pending_death pending;
    pending.position = actor->pos_abs();
    pending.applied_until = actor->get_last_updated();
    pending.work_end = pending.applied_until;
    pending.cause = "body_lethal";
    pending.effect_phase = "body_completed";
    actor->pending_home_death = pending;
    actor->set_part_hp_cur( bodypart_id( "torso" ), 0 );
    REQUIRE( actor->is_dead() );
    overmap_buffer.insert_npc( actor );
    const auto corpse_counts = [&]() {
        int corpses = 0;
        int owned_items = 0;
        for( const item &value : here.i_at( target ) ) {
            if( value.is_corpse() && value.get_corpse_name() == name ) {
                ++corpses;
                value.visit_items( [&]( const item *part, const item * ) {
                    owned_items += part->get_var( "home_pending_test" ) == "owned";
                    return VisitResponse::NEXT;
                } );
            }
        }
        return std::make_pair( corpses, owned_items );
    };
    g->load_npcs( &here );
    CHECK_FALSE( actor->pending_home_death );
    CHECK( actor->pos_abs() == pending.position );
    CHECK( actor->is_dead() != prevent );
    CHECK( corpse_counts() == ( prevent ? std::make_pair( 0, 0 ) : std::make_pair( 1, 1 ) ) );
    if( prevent ) {
        CHECK( actor->is_active() );
    }
    g->load_npcs( &here );
    CHECK( corpse_counts() == ( prevent ? std::make_pair( 0, 0 ) : std::make_pair( 1, 1 ) ) );
}

TEST_CASE( "selected fatal effect resumes later effects after local death handling",
           "[npc][home_pending_death][effect_kill]" )
{
    const bool prevent = GENERATE( false, true );
    CAPTURE( prevent );
    clear_avatar();
    clear_npcs();
    clear_creatures();
    map &here = get_map();
    const tripoint_bub_ms target = get_avatar().pos_bub() + point( 4, 4 );
    here.ter_set( target, ter_id( "t_floor" ) );
    auto original = make_shared_fast<npc>();
    original->normalize();
    original->load_npc_template( npc_template_id( "test_talker" ) );
    original->setID( g->assign_npc_id(), true );
    original->spawn_at_precise( here.get_abs( target ) );
    original->clear_effects();
    if( prevent ) {
        original->death_eocs.push_back( effect_on_condition_id( "EOC_event_NPC_DEATH_test" ) );
    }
    const auto id = original->getID();
    const auto origin = original->pos_abs();
    on_out_of_scope cleanup( [&]() {
        g->remove_npc( id );
        overmap_buffer.remove_npc( id );
        here.i_clear( target );
    } );
    original->add_effect( effect_source( &get_player_character() ), efftype_id( "test_fatalism" ),
                          6_minutes, bodypart_id( "torso" ), false, 3 );
    original->add_effect( efftype_id( "test_vitamineff" ), 6_minutes );
    REQUIRE( original->get_effects().size() == 2 );
    detailed_map_entry_counts counts;
    {
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects capture( *original, "fatal-effect-test", true );
        original->process_effects();
    }
    REQUIRE( original->pending_home_death );
    CHECK( original->pending_home_death->effect_phase == "effect_kill" );
    CHECK( original->pending_home_death->effect == efftype_id( "test_fatalism" ) );
    CHECK( original->pending_home_death->source.get_character_id() == get_player_character().getID() );
    CHECK_FALSE( original->is_dead() );
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
    const time_duration later_duration = original->get_effect_dur( efftype_id( "test_vitamineff" ) );
    CHECK( later_duration == 6_minutes );
    std::ostringstream saved;
    { JsonOut out( saved ); original->serialize( out ); }
    auto reloaded = make_shared_fast<npc>();
    JsonValue data = json_loader::from_string( saved.str() );
    reloaded->deserialize( data.get_object() );
    REQUIRE( reloaded->pending_home_death );
    CHECK( reloaded->pending_home_death->source.get_character_id() == get_player_character().getID() );
    CHECK( reloaded->pos_abs() == origin );
    overmap_buffer.insert_npc( reloaded );
    // A temporary non-bubble map must not consume the decision.
    tinymap alternate;
    alternate.load( project_to<coords::omt>( origin ), false );
    g->load_npcs( alternate.cast_to_map() );
    CHECK( reloaded->pending_home_death );
    g->load_npcs( &here );
    CHECK_FALSE( reloaded->pending_home_death );
    CHECK( reloaded->pos_abs() == origin );
    CHECK( reloaded->is_dead() != prevent );
    CHECK( reloaded->get_effect_dur( efftype_id( "test_vitamineff" ) ) ==
           later_duration - 1_turns );
    if( prevent ) {
        CHECK( reloaded->is_active() );
    } else {
        CHECK( reloaded->get_killer() == &get_player_character() );
    }
    g->load_npcs( &here );
    CHECK_FALSE( reloaded->pending_home_death );
}

TEST_CASE( "selected home world events wait for the real local footprint",
           "[npc][home_world_event]" )
{
    clear_avatar();
    clear_npcs();
    clear_creatures();
    clear_map();
    map &here = get_map();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    auto saved_world = std::move( world );
    world.clear();
    on_out_of_scope restore_world( [&]() {
        clear_creatures();
        world = std::move( saved_world );
    } );
    const tripoint_bub_ms center = get_avatar().pos_bub() + point( 8, 8 );
    const tripoint_bub_ms spore( 0, center.y(), center.z() );
    REQUIRE( here.is_tile_loaded( spore ) );
    REQUIRE_FALSE( here.is_tile_loaded( spore - point( 1, 0 ) ) );
    here.ter_set( center, ter_id( "t_floor" ) );
    here.ter_set( center + point( -1, 0 ), ter_id( "t_wall" ) );
    here.ter_set( center + point( 0, -1 ), ter_id( "t_wall" ) );
    here.ter_set( center + point( -1, -1 ), ter_id( "t_wall" ) );
    here.ter_set( spore, ter_id( "t_floor" ) );
    REQUIRE( here.is_cornerfloor( center ) );
    const tripoint_bub_ms edge_corner( 0, center.y() + 20, center.z() );
    const auto edge_origin = edge_corner + point( 6, 0 );
    here.ter_set( edge_corner, ter_id( "t_floor" ) );
    here.ter_set( edge_corner + point( 1, 0 ), ter_id( "t_wall" ) );
    here.ter_set( edge_corner + point( 0, -1 ), ter_id( "t_wall" ) );
    here.ter_set( edge_corner + point( 1, -1 ), ter_id( "t_wall" ) );
    REQUIRE( here.is_cornerfloor( edge_corner ) );
    REQUIRE( here.inbounds( edge_origin - point( 6, 0 ) ) );
    REQUIRE_FALSE( here.inbounds( edge_origin - point( 7, 0 ) ) );
    const auto serialize_and_reload = [&]() {
        std::ostringstream saved;
        { JsonOut json( saved ); world.serialize( json ); }
        JsonValue value = json_loader::from_string( saved.str() );
        world.deserialize( value.get_object() );
    };
    // No selected outcome means no event and no local world action.
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.empty() );
    const auto kind = bandit_live_world::home_world_event_kind::fungal_spore;
    REQUIRE( world.enqueue_home_world_event( { "spore-one", kind, here.get_abs( spore ) } ) );
    CHECK_FALSE( world.enqueue_home_world_event( { "spore-one", kind, here.get_abs( spore ) } ) );
    REQUIRE( world.enqueue_home_world_event( { "rift-one",
             bandit_live_world::home_world_event_kind::tindalos_rift, here.get_abs( center ) } ) );
    REQUIRE( world.enqueue_home_world_event( { "elsewhere", kind,
             here.get_abs( center ) + tripoint( 1000, 1000, 0 ) } ) );
    REQUIRE( world.enqueue_home_world_event( { "edge-rift",
             bandit_live_world::home_world_event_kind::tindalos_rift,
             here.get_abs( edge_origin ) } ) );
    serialize_and_reload();
    REQUIRE( world.pending_home_world_events.size() == 4 );
    // A real occupied-tile refusal retains the same selected spore event.
    REQUIRE( g->place_critter_at( mtype_id( "mon_zombie" ), spore ) );
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.size() == 3 );
    CHECK( here.get_field( center, field_type_id( "fd_tindalos_rift" ) ) );
    CHECK_FALSE( here.get_field( edge_corner, field_type_id( "fd_tindalos_rift" ) ) );
    serialize_and_reload();
    REQUIRE( world.pending_home_world_events.size() == 3 );
    clear_creatures();
    // The record has no NPC owner, so the origin actor need not remain here.
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.size() == 2 );
    const monster *spawned = get_creature_tracker().creature_at<monster>( spore );
    REQUIRE( spawned );
    CHECK( spawned->type->id == mtype_id( "mon_spore" ) );
    serialize_and_reload();
    REQUIRE( world.pending_home_world_events.size() == 2 );
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.size() == 2 );
    CHECK( get_creature_tracker().creature_at<monster>( spore ) == spawned );
}

TEST_CASE( "home fungal event is retained at the creature cap",
           "[npc][home_world_event][creature_cap]" )
{
    clear_avatar();
    clear_npcs();
    clear_creatures();
    clear_map();
    map &here = get_map();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    auto saved_world = std::move( world );
    world.clear();
    on_out_of_scope cleanup( [&]() {
        clear_creatures();
        world = std::move( saved_world );
    } );
    const tripoint_bub_ms target = get_avatar().pos_bub() + point( 20, 20 );
    here.ter_set( target, ter_id( "t_floor" ) );
    REQUIRE( world.enqueue_home_world_event( { "capped-spore",
             bandit_live_world::home_world_event_kind::fungal_spore, here.get_abs( target ) } ) );
    for( int x = -15; x <= 15 && g->num_creatures() < 250; ++x ) {
        for( int y = -15; y <= 15 && g->num_creatures() < 250; ++y ) {
            const tripoint_bub_ms pos = get_avatar().pos_bub() + point( x, y );
            if( pos != target && pos != get_avatar().pos_bub() ) {
                here.ter_set( pos, ter_id( "t_floor" ) );
                g->place_critter_at( mtype_id( "mon_zombie" ), pos );
            }
        }
    }
    const auto serialize_and_reload = [&]() {
        std::ostringstream saved;
        { JsonOut json( saved ); world.serialize( json ); }
        JsonValue value = json_loader::from_string( saved.str() );
        world.deserialize( value.get_object() );
    };
    REQUIRE( g->num_creatures() >= 250 );
    g->load_npcs( &here );
    REQUIRE( world.pending_home_world_events.size() == 1 );
    CHECK( world.pending_home_world_events.front().id == "capped-spore" );
    CHECK_FALSE( get_creature_tracker().creature_at<monster>( target ) );
    serialize_and_reload();
    REQUIRE( world.pending_home_world_events.size() == 1 );
    clear_creatures();
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.empty() );
    const monster *spawned = get_creature_tracker().creature_at<monster>( target );
    REQUIRE( spawned );
    CHECK( spawned->type->id == mtype_id( "mon_spore" ) );
    serialize_and_reload();
    CHECK( world.pending_home_world_events.empty() );
    g->load_npcs( &here );
    CHECK( get_creature_tracker().creature_at<monster>( target ) == spawned );
}

TEST_CASE( "home effect context keeps bodily loss without cosmetic fields",
           "[npc][home_effect_context]" )
{
    clear_avatar();
    clear_npcs();
    clear_creatures();
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms pos = get_avatar().pos_bub() + point( 5, 5 );
    npc body = create_model();
    body.spawn_at_precise( here.get_abs( pos ) );
    body.stomach.ingest( { 0_ml, 250_ml, {} } );
    REQUIRE( body.stomach.contains() > 0_ml );
    detailed_map_entry_counts counts;
    {
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects home( body, "body-test" );
        body.vomit();
        CHECK( body.stomach.contains() == 0_ml );
        CHECK( body.has_effect( efftype_id( "nausea" ) ) );
        const int before_blood = body.vitamin_get( vitamin_id( "blood" ) );
        body.add_effect( efftype_id( "bleed" ), 1_hours, bodypart_id( "torso" ), false, 40, true );
        CHECK( body.vitamin_get( vitamin_id( "blood" ) ) < before_blood );
        for( const auto &tile : here.points_in_radius( pos, 2 ) ) {
            CHECK_FALSE( here.get_field( tile, field_type_id( "fd_bile" ) ) );
            CHECK_FALSE( here.get_field( tile, field_type_id( "fd_blood" ) ) );
        }
    }
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
    // The regular local path still produces bile for the same physical act.
    body.stomach.ingest( { 0_ml, 250_ml, {} } );
    body.vomit();
    bool bile = false;
    for( const auto &tile : here.points_in_radius( pos, 2 ) ) {
        bile |= here.get_field( tile, field_type_id( "fd_bile" ) ) != nullptr;
    }
    CHECK( bile );
}

namespace
{
class home_effect_test_npc : public npc
{
    public:
        using Character::process_one_effect;
};
}

TEST_CASE( "home fungal producer records only a selected spore outcome",
           "[npc][home_fungal_producer]" )
{
    clear_avatar();
    clear_npcs();
    clear_creatures();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    auto saved_world = std::move( world );
    const auto saved_rng = rng_get_engine();
    world.clear();
    on_out_of_scope restore( [&]() {
        world = std::move( saved_world );
        rng_get_engine() = saved_rng;
    } );
    home_effect_test_npc body;
    body.normalize();
    body.setID( g->assign_npc_id(), true );
    body.spawn_at_precise( get_avatar().pos_abs() + tripoint( 5, 5, 0 ) );
    const efftype_id fungus( "fungus" );
    REQUIRE( fungus.is_valid() );
    effect symptoms( effect_source::empty(), &fungus.obj(), 18_hours,
                     bodypart_str_id::NULL_ID(), false, 3, calendar::turn );
    REQUIRE( symptoms.get_intensity() == 3 );
    REQUIRE_FALSE( body.resists_effect( symptoms ) );
    const int denominator = 6000 + ( body.get_lifestyle() / 10 ) * 48;
    unsigned chosen = 0;
    for( unsigned seed = 1; seed < 200000; ++seed ) {
        rng_set_engine_seed( seed );
        if( one_in( denominator ) ) {
            bool spore = false;
            for( int i = 0; i < 8; ++i ) {
                spore |= one_in( 4 );
            }
            if( spore ) {
                chosen = seed;
                break;
            }
        }
    }
    REQUIRE( chosen != 0 );
    // Seed 0 is first checked as a genuine failed trigger, not as a fabricated event.
    rng_set_engine_seed( 0 );
    REQUIRE_FALSE( one_in( denominator ) );
    rng_set_engine_seed( 0 );
    {
        scoped_npc_home_effects capture( body, "fungus-no-trigger" );
        body.process_one_effect( symptoms, false );
    }
    CHECK( world.pending_home_world_events.empty() );
    rng_set_engine_seed( chosen );
    detailed_map_entry_counts counts;
    {
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects capture( body, "fungus-selected" );
        body.process_one_effect( symptoms, false );
    }
    REQUIRE_FALSE( world.pending_home_world_events.empty() );
    for( const auto &event : world.pending_home_world_events ) {
        CHECK( event.kind == bandit_live_world::home_world_event_kind::fungal_spore );
        CHECK( square_dist( event.origin.xy(), body.pos_abs().xy() ) == 1 );
    }
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
}

TEST_CASE( "home fungal symptoms preserve native cough, spasm and sickness",
           "[npc][home_fungal_producer][bodily_symptoms]" )
{
    enum symptom { cough, spasm, sickness };
    const symptom selected = GENERATE( cough, spasm, sickness );
    CAPTURE( selected );
    override_option food( "NO_NPC_FOOD", "false" );
    clear_avatar();
    clear_npcs();
    sounds::reset_sounds();
    const auto saved_rng = rng_get_engine();
    on_out_of_scope restore( [&]() {
        rng_get_engine() = saved_rng;
        sounds::reset_sounds();
    } );
    home_effect_test_npc body;
    body.normalize();
    body.setID( g->assign_npc_id(), true );
    body.spawn_at_precise( get_avatar().pos_abs() + tripoint( 5, 5, 0 ) );
    const efftype_id fungus( "fungus" );
    effect symptoms( effect_source::empty(), &fungus.obj(), selected == cough ? 1_hours : 7_hours,
                     bodypart_str_id::NULL_ID(), false, selected == cough ? 1 : 2, calendar::turn );
    REQUIRE_FALSE( body.resists_effect( symptoms ) );
    const int bonus = body.get_lifestyle() / 10;
    unsigned chosen = 0;
    for( unsigned seed = 1; seed < 200000 && chosen == 0; ++seed ) {
        rng_set_engine_seed( seed );
        if( selected == cough ) {
            if( one_in( 960 + bonus * 6 ) ) {
                chosen = seed;
            }
        } else if( one_in( 3600 + bonus * 18 ) ) {
            if( selected == spasm ) {
                chosen = seed;
            }
        } else if( selected == sickness &&
                   ( x_in_y( body.vomit_mod(), 4800 + bonus * 24 ) || one_in( 12000 + bonus * 60 ) ) &&
                   rng( 0, 70 ) >= body.get_str() ) {
            chosen = seed;
        }
    }
    REQUIRE( chosen != 0 );
    const bodypart_id torso( "torso" );
    const int hp = body.get_part_hp_cur( torso );
    const int hunger = body.get_hunger();
    const int thirst = body.get_thirst();
    const auto original_duration = symptoms.get_duration();
    body.set_moves( 0 );
    detailed_map_entry_counts counts;
    {
        rng_set_engine_seed( chosen );
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects capture( body, "fungal-bodily-symptoms" );
        body.process_one_effect( symptoms, false );
    }
    CHECK( symptoms.get_duration() == original_duration + 1_turns );
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
    CHECK( body.get_moves() < 0 );
    if( selected == cough ) {
        CHECK( body.has_effect( efftype_id( "disrupted_sleep" ) ) );
        CHECK( sounds::get_monster_sounds().first.empty() );
        CHECK( body.get_part_hp_cur( torso ) == hp );
        // The same selection still generates the native sound when local.
        rng_set_engine_seed( chosen );
        body.process_one_effect( symptoms, false );
        CHECK_FALSE( sounds::get_monster_sounds().first.empty() );
    } else if( selected == spasm ) {
        CHECK( body.get_part_hp_cur( torso ) <= hp - 5 );
    } else {
        CHECK( body.get_part_hp_cur( torso ) < hp );
        CHECK( body.get_hunger() > hunger );
        CHECK( body.get_thirst() - thirst == body.get_hunger() - hunger );
    }
}

TEST_CASE( "home fungal chest rupture applies native damage, bleeding and lethal selection",
           "[npc][home_fungal_producer][chest_rupture]" )
{
    const bool lethal = GENERATE( false, true );
    CAPTURE( lethal );
    clear_avatar();
    clear_npcs();
    const auto saved_rng = rng_get_engine();
    on_out_of_scope restore_rng( [&]() { rng_get_engine() = saved_rng; } );
    home_effect_test_npc body;
    body.normalize();
    body.setID( g->assign_npc_id(), true );
    map &here = get_map();
    body.spawn_at_precise( here.get_abs( tripoint_bub_ms( -2, 60, 0 ) ) );
    REQUIRE_FALSE( here.inbounds( body.pos_abs() ) );
    body.set_mutation( trait_id( "BIONIC_ARM_BASIC_BOTH" ) );
    REQUIRE( body.has_part( bodypart_id( "robofac_arm_bionic_basic_l" ) ) );
    if( lethal ) {
        body.set_mutation( trait_id( "FLIMSY3" ) );
    }
    const bodypart_id torso( "torso" );
    const int hp = body.get_part_hp_cur( torso );
    REQUIRE( hp > 0 );
    REQUIRE( ( hp <= 40 ) == lethal );
    const efftype_id fungus( "fungus" );
    effect symptoms( effect_source::empty(), &fungus.obj(), 18_hours,
                     bodypart_str_id::NULL_ID(), false, 3, calendar::turn );
    REQUIRE( symptoms.get_intensity() == 3 );
    REQUIRE_FALSE( body.resists_effect( symptoms ) );
    const int bonus = body.get_lifestyle() / 10;
    unsigned chosen = 0;
    for( unsigned seed = 1; seed < 200000 && chosen == 0; ++seed ) {
        rng_set_engine_seed( seed );
        if( !one_in( 6000 + bonus * 48 ) && one_in( 36000 + bonus * 240 ) ) {
            chosen = seed;
        }
    }
    REQUIRE( chosen != 0 );
    npc_home_body_context home{};
    detailed_map_entry_counts counts;
    {
        rng_set_engine_seed( chosen );
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects capture( body, "fungal-chest-rupture", true, &home );
        body.process_one_effect( symptoms, false );
    }
    CHECK( body.get_part_hp_cur( torso ) == std::max( 0, hp - 40 ) );
    CHECK( body.get_effect_dur( efftype_id( "bleed" ), torso ) == 30_minutes );
    CHECK( body.is_dead_state() == lethal );
    CHECK( home.lethal_fungal_damage == lethal );
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
}

TEST_CASE( "native damage drop preserves faction ownership on the receiving tile",
           "[npc][home_drop_ownership]" )
{
    clear_avatar();
    clear_npcs();
    clear_map();
    map &here = get_map();
    const tripoint_bub_ms receiving = get_avatar().pos_bub() + point( 5, 5 );
    here.ter_set( receiving, ter_id( "t_floor" ) );
    REQUIRE( here.is_tile_loaded( receiving ) );
    REQUIRE_FALSE( here.veh_at( receiving ) );
    npc body;
    body.normalize();
    body.setID( g->assign_npc_id(), true );
    body.spawn_at_precise( here.get_abs( receiving ) );
    item held( itype_id( "rock" ) );
    const faction_id owner( "free_merchants" );
    const faction_id old_owner( "your_followers" );
    held.set_owner( owner );
    held.set_old_owner( old_owner );
    held.set_var( "damage_drop_test", "tagged" );
    body.set_wielded_item( held );
    REQUIRE( body.get_wielded_item() );
    REQUIRE( body.can_wield( *body.get_wielded_item() ).success() );
    REQUIRE( body.get_wielded_item()->get_owner() == owner );
    const auto original_uid = body.get_wielded_item()->uid().get_value();

    detailed_map_entry_counts counts;
    {
        scoped_detailed_map_entry_counter count( counts );
        body.apply_damage( nullptr, bodypart_id( "arm_l" ), 999 );
        body.apply_damage( nullptr, bodypart_id( "arm_r" ), 999 );
        const tripoint_bub_ms offscreen( -1, receiving.y(), receiving.z() );
        CHECK_FALSE( here.is_tile_loaded( offscreen ) );
        CHECK_FALSE( here.add_item_or_charges_ret_loc( offscreen, held ) );
    }
    CHECK_FALSE( body.is_armed() );
    REQUIRE( here.i_at( receiving ).size() == 1 );
    const item &dropped = *here.i_at( receiving ).begin();
    CHECK( dropped.get_var( "damage_drop_test" ) == "tagged" );
    CHECK( dropped.get_owner() == owner );
    CHECK( dropped.get_old_owner() == old_owner );
    CHECK( dropped.uid().get_value() != original_uid );
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
}

TEST_CASE( "home rift producer retains its original position after actor relocation",
           "[npc][home_rift_producer]" )
{
    clear_avatar();
    clear_npcs();
    clear_creatures();
    clear_map();
    map &here = get_map();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    auto saved_world = std::move( world );
    world.clear();
    on_out_of_scope restore( [&]() {
        world = std::move( saved_world );
    } );
    const tripoint_bub_ms origin = get_avatar().pos_bub() + point( 8, 8 );
    here.ter_set( origin, ter_id( "t_floor" ) );
    here.ter_set( origin + point( -1, 0 ), ter_id( "t_wall" ) );
    here.ter_set( origin + point( 0, -1 ), ter_id( "t_wall" ) );
    here.ter_set( origin + point( -1, -1 ), ter_id( "t_wall" ) );
    REQUIRE( here.is_cornerfloor( origin ) );
    home_effect_test_npc body;
    body.normalize();
    body.setID( g->assign_npc_id(), true );
    body.spawn_at_precise( here.get_abs( origin ) );
    const efftype_id stun( "stunned" );
    effect no_rift( effect_source::empty(), &stun.obj(), 5_turns,
                    bodypart_str_id::NULL_ID(), false, 1, calendar::turn );
    {
        scoped_npc_home_effects capture( body, "rift-no-trigger" );
        body.process_one_effect( no_rift, false );
    }
    CHECK( world.pending_home_world_events.empty() );
    const efftype_id tindrift( "tindrift" );
    REQUIRE( tindrift.is_valid() );
    const tripoint_bub_ms no_corner = origin + point( 22, 0 );
    for( const auto &tile : here.points_in_radius( no_corner, 7 ) ) {
        here.ter_set( tile, ter_id( "t_floor" ) );
        here.furn_set( tile, furn_str_id::NULL_ID() );
    }
    body.spawn_at_precise( here.get_abs( no_corner ) );
    effect no_corner_rift( effect_source::empty(), &tindrift.obj(), 5_turns,
                           bodypart_str_id::NULL_ID(), false, 1, calendar::turn );
    body.process_one_effect( no_corner_rift, false );
    CHECK( no_corner_rift.get_duration() == 5_turns );
    CHECK( world.pending_home_world_events.empty() );
    body.spawn_at_precise( here.get_abs( origin ) );
    effect rift( effect_source::empty(), &tindrift.obj(), 5_turns,
                 bodypart_str_id::NULL_ID(), false, 1, calendar::turn );
    detailed_map_entry_counts counts;
    {
        scoped_detailed_map_entry_counter count( counts );
        scoped_npc_home_effects capture( body, "rift-selected" );
        body.process_one_effect( rift, false );
    }
    REQUIRE( world.pending_home_world_events.size() == 1 );
    CHECK( world.pending_home_world_events.front().origin == here.get_abs( origin ) );
    CHECK( world.pending_home_world_events.front().kind ==
           bandit_live_world::home_world_event_kind::tindalos_rift );
    CHECK_FALSE( here.get_field( origin, field_type_id( "fd_tindalos_rift" ) ) );
    CHECK( counts.loads == 0 );
    CHECK( counts.saves == 0 );
    // Direct relocation is test setup, not native travel evidence.
    body.spawn_at_precise( here.get_abs( origin + point( 15, 0 ) ) );
    std::ostringstream saved;
    { JsonOut json( saved ); world.serialize( json ); }
    JsonValue value = json_loader::from_string( saved.str() );
    world.deserialize( value.get_object() );
    g->load_npcs( &here );
    CHECK( world.pending_home_world_events.empty() );
    CHECK( here.get_field( origin, field_type_id( "fd_tindalos_rift" ) ) );
}

TEST_CASE( "offscreen body context supplies sleep and area temperature without a map",
           "[npc][home_body_context]" )
{
    override_option needs_enabled( "NO_NPC_FOOD", "false" );
    npc body = create_model();
    body.set_sleepiness( 800 );
    body.add_effect( efftype_id( "stunned" ), 10_minutes );
    body.set_mutation( trait_id( "TRANSPIRATION" ) );
    npc_home_body_context cold{ { 5, 0.5f, true, true }, units::from_celsius( 5 ), true };
    npc_home_body_context warm = cold;
    warm.area_temperature = units::from_celsius( 35 );
    submap_load_counts counts;
    scoped_submap_load_counter load_counter( counts );
    const needs_rates cold_rates = body.calc_needs_rates( &cold );
    const needs_rates warm_rates = body.calc_needs_rates( &warm );
    CHECK( warm_rates.thirst > cold_rates.thirst );
    CHECK( warm_rates.recovery > 0 );
    const int before = body.get_sleepiness();
    body.update_needs( 60, &warm );
    CHECK( body.get_sleepiness() < before );
    CHECK_FALSE( body.has_effect( effect_sleep ) );
    const time_point saved_turn = calendar::turn;
    on_out_of_scope restore_turn( [saved_turn]() {
        calendar::turn = saved_turn;
    } );
    const time_point from = body.get_last_updated();
    calendar::turn = from + 5_minutes;
    const auto id = body.getID();
    body.update_body( from, calendar::turn, &warm );
    CHECK( body.getID() == id );
    CHECK( body.get_last_updated() == from );
    CHECK( body.get_effect_dur( efftype_id( "stunned" ) ) == 10_minutes );
    CHECK_FALSE( body.has_effect( effect_sleep ) );
    body.set_sleepiness( -20 );
    body.update_needs( 60, &warm );
    CHECK_FALSE( warm.asleep );
    CHECK_FALSE( body.has_effect( effect_sleep ) );
    CHECK( counts.lookup_calls == 0 );
    CHECK( counts.unserialize_calls == 0 );
    CHECK( counts.deserialize_calls == 0 );
}

TEST_CASE( "NPC activity accounting follows the throttled body's elapsed interval",
           "[npc][npc_activity_elapsed]" )
{
    const time_point old_turn = calendar::turn;
    on_out_of_scope restore_time( [old_turn]() {
        calendar::turn = old_turn;
    } );
    calendar::turn = calendar::turn_zero + 50000_turns;
    npc body = create_model();
    JsonValue initial = json_loader::from_string(
                            R"({"current_activity":1.0,"activity_reset":false,"num_events":1})" );
    body.activity_history.deserialize( initial.get_object() );
    body.on_unload();
    const auto events = [&]() {
        std::ostringstream bytes;
        { JsonOut out( bytes ); body.activity_history.serialize( out ); }
        JsonValue value = json_loader::from_string( bytes.str() );
        const JsonObject history = value.get_object();
        history.allow_omitted_members();
        return history.get_int( "num_events" );
    };
    calendar::turn += 10_turns;
    body.npc_update_body();
    CHECK( events() == 11 );
    body.npc_update_body();
    CHECK( events() == 11 );
    calendar::turn += 1_turns;
    body.npc_update_body();
    CHECK( events() == 11 );
    calendar::turn += 1_turns;
    CHECK( body.catch_up_body() == 2_turns );
    CHECK( events() == 13 );
    CHECK( body.catch_up_body() == 0_turns );
    CHECK( events() == 13 );
}

TEST_CASE( "snippet-tag-test" )
{
    // Actually used tags
    static const std::set<std::string> npc_talk_tags = {
        {
            "<name_b>", "<name_g>", "<hungry>", "<thirsty>",
            "<general_danger>", "<kill_npc>", "<combat_noise_warning>",
            "<fire_in_the_hole>", "<hello>", "<swear!>",
            "<lets_talk>", "<freaking>", "<acknowledged>",
            "<wait>", "<keep_up>", "<im_leaving_you>",
            "<done_conversation_section>", "<end_talking_bye>",
            "<end_talking_later>", "<end_talking_leave>",
        }
    };

    for( const auto &tag : npc_talk_tags ) {
        for( int i = 0; i < 100; i++ ) {
            CHECK( SNIPPET.random_from_category( tag ).has_value() );
        }
    }

    // Special tags, those should have no replacements
    static const std::set<std::string> special_tags = {
        {
            "<yrwp>", "<mywp>", "<ammo>"
        }
    };

    for( const std::string &tag : special_tags ) {
        for( int i = 0; i < 100; i++ ) {
            CHECK( !SNIPPET.random_from_category( tag ).has_value() );
        }
    }
}

/* Test setup. Player should always be at top-left.
 *
 * U is the player, V is vehicle, # is wall, R is rubble & acid with NPC on it,
 * A is acid with NPC on it, W/M is vehicle & acid with (follower/non-follower) NPC on it,
 * B/C is acid with (follower/non-follower) NPC on it.
 */
static constexpr int height = 5, width = 17;
// NOLINTNEXTLINE(cata-use-mdarray,modernize-avoid-c-arrays)
static constexpr char setup[height][width + 1] = {
    "U ###############",
    "V #R#AAA#W# # #C#",
    "  #A#A#A# #M#B# #",
    "  ###AAA#########",
    "    #####        ",
};

static void check_npc_movement( const tripoint_bub_ms &origin )
{
    INFO( "Should not crash from infinite recursion" );
    creature_tracker &creatures = get_creature_tracker();
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            switch( setup[y][x] ) {
                case 'A':
                case 'R':
                case 'W':
                case 'M':
                case 'B':
                case 'C':
                    tripoint_bub_ms p = origin + point( x, y );
                    npc *guy = creatures.creature_at<npc>( p );
                    REQUIRE( guy != nullptr );
                    guy->move();
                    break;
            }
        }
    }

    INFO( "NPC on acid should not acquire unstable footing status" );
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            if( setup[y][x] == 'A' ) {
                tripoint_bub_ms p = origin + point( x, y );
                npc *guy = creatures.creature_at<npc>( p );
                REQUIRE( guy != nullptr );
                CHECK( !guy->has_effect( effect_bouldering ) );
            }
        }
    }

    INFO( "NPC on rubbles should not lose unstable footing status" );
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            if( setup[y][x] == 'R' ) {
                tripoint_bub_ms p = origin + point( x, y );
                npc *guy = creatures.creature_at<npc>( p );
                REQUIRE( guy != nullptr );
                CHECK( guy->has_effect( effect_bouldering ) );
            }
        }
    }

    INFO( "NPC in vehicle should not escape from dangerous terrain" );
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            switch( setup[y][x] ) {
                case 'W':
                case 'M':
                    CAPTURE( setup[y][x] );
                    tripoint_bub_ms p = origin + point( x, y );
                    npc *guy = creatures.creature_at<npc>( p );
                    CHECK( guy != nullptr );
                    break;
            }
        }
    }

    INFO( "NPC not in vehicle should escape from dangerous terrain" );
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            switch( setup[y][x] ) {
                case 'B':
                case 'C':
                    tripoint_bub_ms p = origin + point( x, y );
                    npc *guy = creatures.creature_at<npc>( p );
                    CHECK( guy == nullptr );
                    break;
            }
        }
    }
}

static npc *make_companion( const tripoint_bub_ms &npc_pos )
{
    map &here = get_map();

    shared_ptr_fast<npc> guy = make_shared_fast<npc>();
    guy->normalize();
    guy->randomize();
    guy->spawn_at_precise( get_map().get_abs( npc_pos ) );
    overmap_buffer.insert_npc( guy );
    g->load_npcs();
    guy->companion_mission_role_id.clear();
    guy->guard_pos = std::nullopt;
    clear_character( *guy );
    guy->setpos( here, npc_pos );
    talk_function::follow( *guy );

    return get_creature_tracker().creature_at<npc>( npc_pos );
}

TEST_CASE( "npc-board-player-vehicle" )
{
    REQUIRE_FALSE( test_data::npc_boarding_data.empty() );

    for( std::pair<const std::string, npc_boarding_test_data> &given : test_data::npc_boarding_data ) {
        GIVEN( given.first ) {
            npc_boarding_test_data &data = given.second;
            g->place_player( data.player_pos );
            clear_map_without_vision();
            map &here = get_map();
            Character &pc = get_player_character();

            vehicle *veh = here.add_vehicle( data.veh_prototype, data.player_pos, 0_degrees, 100,
                                             veh_spawn_status::PRISTINE );
            REQUIRE( veh != nullptr );
            here.board_vehicle( data.player_pos, &pc );
            REQUIRE( pc.in_vehicle );

            npc *companion = make_companion( data.npc_pos );
            REQUIRE( companion != nullptr );
            REQUIRE( companion->get_attitude() == NPCATT_FOLLOW );
            REQUIRE( companion->path_settings->allow_open_doors );
            REQUIRE( companion->path_settings->allow_unlock_doors );

            /* Uncomment for some extra info when test fails
            debug_mode = true;
            debugmode::enabled_filters.clear();
            debugmode::enabled_filters.emplace( debugmode::DF_NPC );
            REQUIRE( debugmode::enabled_filters.size() == 1 );
            */

            int turns = 0;
            while( turns++ < 100 && companion->pos_bub() != data.npc_target ) {
                companion->set_moves( 100 );
                /* Uncommment for extra debug info
                tripoint npc_pos = companion->pos();
                optional_vpart_position vp = here.veh_at( npc_pos );
                vehicle *veh = veh_pointer_or_null( vp );
                add_msg( m_info, "%s is at %d %d %d and sees t: %s, f: %s, v: %s (%s)",
                         companion->name, npc_pos.x, npc_pos.y, npc_pos.z,
                         here.tername( npc_pos ),
                         here.furnname( npc_pos ),
                         vp ? remove_color_tags( vp->part_displayed()->part().name() ) : "",
                         veh ? veh->name : " " );
                */
                companion->move();
            }

            CAPTURE( companion->path );
            if( !companion->path.empty() ) {
                tripoint_bub_ms &p = companion->path.front();

                int part = -1;
                const vehicle *veh = here.veh_at_internal( p, part );
                if( veh ) {
                    const vehicle_part &vp = veh->part( part );
                    CHECK_FALSE( vp.info().has_flag( VPFLAG_OPENABLE ) );

                    std::string part_name = remove_color_tags( vp.name() );
                    UNSCOPED_INFO( "target tile: " << p.to_string() << " - vehicle part : " << part_name );

                    int hp = vp.hp();
                    int bash = std::accumulate( companion->path_settings->bash_strength.begin(),
                                                companion->path_settings->bash_strength.end(), 0,
                    []( int so_far, const std::pair<damage_type_id, int> &dam ) {
                        return so_far + static_cast<int>( dam.second * dam.first->bash_conversion_factor );
                    } );
                    UNSCOPED_INFO( "part hp: " << hp << " - bash strength: " << bash );

                    const auto vpobst = vpart_position( const_cast<vehicle &>( *veh ), part ).obstacle_at_part();
                    part = vpobst ? vpobst->part_index() : -1;
                    int open = veh->next_part_to_open( part, true );
                    int lock = veh->next_part_to_unlock( part, true );

                    if( open >= 0 ) {
                        const vehicle_part &vp_open = veh->part( open );
                        UNSCOPED_INFO( "open part " << vp_open.name() );
                    }
                    if( lock >= 0 ) {
                        const vehicle_part &vp_lock = veh->part( lock );
                        UNSCOPED_INFO( "lock part " << vp_lock.name() );
                    }
                }
            }
            CHECK( companion->pos_bub() == data.npc_target );
        }
    }
}

TEST_CASE( "npc-movement" )
{
    const ter_id t_wall_metal( "t_wall_metal" );
    const ter_id t_floor( "t_floor" );
    const furn_id f_rubble( "f_rubble" );

    g->place_player( { 60, 60, 0 } );

    clear_map_without_vision();

    creature_tracker &creatures = get_creature_tracker();
    Character &player_character = get_player_character();
    map &here = get_map();
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            const char type = setup[y][x];
            const tripoint_bub_ms p = player_character.pos_bub() + point( x, y );
            // create walls
            if( type == '#' ) {
                here.ter_set( p, t_wall_metal );
            } else {
                here.ter_set( p, t_floor );
            }
            // spawn acid
            // a copy is needed because we will remove elements from it
            const field fs = here.field_at( p );
            for( const auto &f : fs ) {
                here.remove_field( p, f.first );
            }
            if( type == 'A' || type == 'R' || type == 'W' || type == 'M'
                || type == 'B' || type == 'C' ) {

                here.add_field( p, fd_acid, 3 );
            }
            // spawn rubbles
            if( type == 'R' ) {
                here.furn_set( p, f_rubble );
            } else {
                here.furn_set( p, furn_str_id::NULL_ID() );
            }
            // create vehicles
            if( type == 'V' || type == 'W' || type == 'M' ) {
                vehicle *veh = here.add_vehicle( vehicle_prototype_none, p, 270_degrees, 0,
                                                 veh_spawn_status::UNDAMAGED );
                REQUIRE( veh != nullptr );
                veh->install_part( here, point_rel_ms::zero, vpart_frame );
                veh->install_part( here, point_rel_ms::zero, vpart_seat );
                here.add_vehicle_to_cache( veh );
            }
            // spawn npcs
            if( type == 'A' || type == 'R' || type == 'W' || type == 'M'
                || type == 'B' || type == 'C' ) {

                shared_ptr_fast<npc> guy = make_shared_fast<npc>();
                guy->normalize();
                guy->randomize();
                guy->remove_worn_items_with( [&]( const item & armor ) {
                    return armor.covers( bodypart_id( "foot_r" ) ) || armor.covers( bodypart_id( "foot_l" ) );
                } );
                REQUIRE( !guy->is_immune_field( fd_acid ) );
                guy->spawn_at_precise( get_map().get_abs( p ) );
                // Set the shopkeep mission; this means that
                // the NPC deems themselves to be guarding and stops them
                // wandering off in search of distant ammo caches, etc.
                guy->mission = NPC_MISSION_SHOPKEEP;
                overmap_buffer.insert_npc( guy );
                g->load_npcs();
                guy->set_attitude( ( type == 'M' || type == 'C' ) ? NPCATT_NULL : NPCATT_FOLLOW );
            }
        }
    }

    // check preconditions
    for( int y = 0; y < height; ++y ) {
        for( int x = 0; x < width; ++x ) {
            const char type = setup[y][x];
            const tripoint_bub_ms p = player_character.pos_bub() + point( x, y );
            if( type == '#' ) {
                REQUIRE( !here.passable( p ) );
            } else {
                REQUIRE( here.passable( p ) );
            }
            if( type == 'R' ) {
                REQUIRE( here.has_flag( "UNSTABLE", p ) );
            } else {
                REQUIRE( !here.has_flag( "UNSTABLE", p ) );
            }
            if( type == 'V' || type == 'W' || type == 'M' ) {
                REQUIRE( here.veh_at( p ).part_with_feature( VPFLAG_BOARDABLE, true ).has_value() );
            } else {
                REQUIRE( !here.veh_at( p ).part_with_feature( VPFLAG_BOARDABLE, true ).has_value() );
            }
            npc *guy = creatures.creature_at<npc>( p );
            if( type == 'A' || type == 'R' || type == 'W' || type == 'M'
                || type == 'B' || type == 'C' ) {

                REQUIRE( guy != nullptr );
                REQUIRE( guy->is_dangerous_fields( here.field_at( p ) ) );
            } else {
                REQUIRE( guy == nullptr );
            }
        }
    }

    SECTION( "NPCs escape dangerous terrain by pushing other NPCs" ) {
        check_npc_movement( player_character.pos_bub() );
    }

    SECTION( "Player in vehicle & NPCs escaping dangerous terrain" ) {
        const tripoint_bub_ms origin = player_character.pos_bub();

        for( int y = 0; y < height; ++y ) {
            for( int x = 0; x < width; ++x ) {
                if( setup[y][x] == 'V' ) {
                    g->place_player( player_character.pos_bub() + point( x, y ) );
                    break;
                }
            }
        }

        check_npc_movement( origin );
    }
}

TEST_CASE( "npc_can_target_player" )
{
    g->faction_manager_ptr->create_if_needed();

    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    Character &player_character = get_player_character();
    npc &hostile = spawn_npc( player_character.pos_bub().xy() + point::south, "thug" );
    REQUIRE( rl_dist( player_character.pos_bub(), hostile.pos_bub() ) <= 1 );
    hostile.set_attitude( NPCATT_KILL );
    hostile.name = "Enemy NPC";

    INFO( get_list_of_npcs( "NPCs after spawning one" ) );
    INFO( get_list_of_monsters( "Monsters after spawning NPC" ) );

    hostile.regen_ai_cache();
    REQUIRE( hostile.current_target() != nullptr );
    CHECK( hostile.current_target() == static_cast<Creature *>( &player_character ) );
}

TEST_CASE( "npc_aim_only_spends_moves_for_useful_improvement", "[npc_ai][aim]" )
{
    clear_map_without_vision();

    standard_npc guy( "Aim tester" );
    clear_character( guy, true );
    const Target_attributes target;

    SECTION( "no wielded weapon" ) {
        guy.set_moves( 10 );
        guy.recoil = MAX_RECOIL;
        const int initial_moves = guy.get_moves();
        const double initial_recoil = guy.recoil;

        REQUIRE_FALSE( guy.get_wielded_item() );
        guy.aim( target );

        CHECK( guy.get_moves() == initial_moves );
        CHECK( guy.recoil == initial_recoil );
    }

    SECTION( "negligible improvement" ) {
        arm_shooter( guy, itype_M24 );
        const item_location weapon = guy.get_wielded_item();
        REQUIRE( weapon );
        const aim_mods_cache aim_cache = guy.gen_aim_mods_cache( *weapon );
        guy.set_moves( 10 );
        guy.recoil = aim_cache.limit + MIN_RECOIL_IMPROVEMENT / 2.0;
        const int initial_moves = guy.get_moves();
        const double initial_recoil = guy.recoil;
        const double aim_amount = guy.aim_per_move( *weapon, guy.recoil, target,
                                  aim_cache );

        REQUIRE( aim_amount > 0.0 );
        REQUIRE( aim_amount <= MIN_RECOIL_IMPROVEMENT );
        guy.aim( target );

        CHECK( guy.get_moves() == initial_moves );
        CHECK( guy.recoil == initial_recoil );
    }

    SECTION( "useful improvement" ) {
        arm_shooter( guy, itype_M24 );
        const item_location weapon = guy.get_wielded_item();
        REQUIRE( weapon );
        const aim_mods_cache aim_cache = guy.gen_aim_mods_cache( *weapon );
        guy.set_moves( 10 );
        guy.recoil = MAX_RECOIL;
        const int initial_moves = guy.get_moves();
        const double initial_recoil = guy.recoil;

        REQUIRE( guy.aim_per_move( *weapon, guy.recoil, target,
                                   aim_cache ) > MIN_RECOIL_IMPROVEMENT );
        guy.aim( target );

        CHECK( guy.get_moves() < initial_moves );
        CHECK( guy.recoil < initial_recoil );
    }
}

static void advance_turn( Character &guy )
{
    guy.process_turn();
    calendar::turn += 1_turns;
}

TEST_CASE( "npc_uses_guns", "[npc_ai]" )
{
    g->faction_manager_ptr->create_if_needed();

    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    Character &player_character = get_player_character();
    point five_tiles_south = {0, 5};
    npc &hostile = spawn_npc( player_character.pos_bub().xy() + five_tiles_south, "thug" );
    hostile.clear_worn();
    hostile.invalidate_crafting_inventory();
    hostile.remove_weapon();
    hostile.clear_mutations();
    hostile.set_body();
    hostile.mutation_category_level.clear();
    hostile.clear_bionics();
    REQUIRE( rl_dist( player_character.pos_bub(), hostile.pos_bub() ) >= 4 );
    hostile.set_attitude( NPCATT_KILL );
    hostile.name = "Enemy NPC";
    arm_shooter( hostile, itype_M24 );
    // Give them an excuse to use it by making them aware the player (an enemy) exists
    arm_shooter( player_character, itype_M24 );
    hostile.regen_ai_cache();
    float danger_around = hostile.danger_assessment();
    CHECK( danger_around > 1.0f );
    // Now give them a TON of junk
    for( item &some_trash : item_group::items_from( Item_spawn_data_SUS_trash_forest_manmade ) ) {
        hostile.i_add( some_trash );
    }
    hostile.wield_better_weapon();

    advance_turn( hostile );
    advance_turn( hostile );
    advance_turn( hostile );

    REQUIRE( hostile.get_wielded_item().get_item()->is_gun() );
}

TEST_CASE( "npc_prefers_guns", "[npc_ai]" )
{
    g->faction_manager_ptr->create_if_needed();

    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    Character &player_character = get_player_character();
    point five_tiles_south = {0, 5};
    npc &hostile = spawn_npc( player_character.pos_bub().xy() + five_tiles_south, "thug" );
    hostile.clear_worn();
    hostile.invalidate_crafting_inventory();
    hostile.remove_weapon();
    hostile.clear_mutations();
    hostile.set_body();
    hostile.mutation_category_level.clear();
    hostile.clear_bionics();
    REQUIRE( rl_dist( player_character.pos_bub(), hostile.pos_bub() ) >= 4 );
    hostile.set_attitude( NPCATT_KILL );
    hostile.name = "Enemy NPC";
    item backpack( itype_debug_backpack );
    hostile.wear_item( backpack );
    // Give them a bat and a belt
    hostile.i_add( item( itype_leather_belt ) );
    hostile.i_add( item( itype_bat ) );
    // Make them realize we exist and COULD maybe hurt them! Or something. Otherwise they won't re-wield.
    arm_shooter( player_character, itype_M24 );
    hostile.regen_ai_cache();
    float danger_around = hostile.danger_assessment();
    CHECK( danger_around > 1.0f );
    CAPTURE( hostile.evaluate_weapon( null_item_reference() ) );
    CAPTURE( hostile.evaluate_weapon( item( itype_bat ) ) );
    hostile.wield_better_weapon();
    REQUIRE( hostile.get_wielded_item() );
    CAPTURE( hostile.get_wielded_item().get_item()->tname() );
    CHECK( !hostile.get_wielded_item().get_item()->is_gun() );
    // Now give them a gun and some magazines
    for( item &some_gun_item : item_group::items_from( Item_spawn_data_test_NPC_guns ) ) {
        hostile.i_add( some_gun_item );
    }
    hostile.wield_better_weapon();
    CHECK( hostile.get_wielded_item().get_item()->is_gun() );

    //Now give them some time to choose their belt instead
    advance_turn( hostile );
    advance_turn( hostile );
    advance_turn( hostile );

    CAPTURE( hostile.get_wielded_item().get_item()->tname() );
    REQUIRE( hostile.get_wielded_item().get_item()->is_gun() );
}

TEST_CASE( "npc_character_threat_evaluator_is_deterministic_and_sensitive",
           "[npc][character_threat_evaluator]" )
{
    standard_npc evaluator( "Evaluator" );
    standard_npc unarmed_candidate( "Unarmed candidate" );
    standard_npc armed_candidate( "Armed candidate" );
    clear_character( evaluator, true );
    clear_character( unarmed_candidate, true );
    clear_character( armed_candidate, true );
    evaluator.personality.aggression = 0;
    unarmed_candidate.set_all_parts_hp_to_max();
    armed_candidate.set_all_parts_hp_to_max();
    armed_candidate.set_wielded_item( item( itype_bat ) );

    const float unarmed_threat = evaluator.evaluate_character_threat_without_perception_fuzz(
                                     unarmed_candidate, false, true );
    const float armed_threat = evaluator.evaluate_character_threat_without_perception_fuzz(
                                   armed_candidate, false, true );
    CHECK( evaluator.evaluate_character_threat_without_perception_fuzz(
               armed_candidate, false, true ) == armed_threat );
    CHECK( armed_threat > unarmed_threat );

    // NOLINTNEXTLINE(cata-determinism)
    const cata_default_random_engine saved_engine = rng_get_engine();
    on_out_of_scope restore_rng( [saved_engine]() {
        rng_get_engine() = saved_engine;
    } );
    constexpr unsigned int evaluator_seed = 424242;
    rng_set_engine_seed( evaluator_seed );
    const float wrapped_threat = evaluator.evaluate_character(
                                     armed_candidate, false, true );
    // NOLINTNEXTLINE(cata-determinism)
    const cata_default_random_engine wrapped_engine = rng_get_engine();
    rng_set_engine_seed( evaluator_seed );
    const float deterministic_threat =
        evaluator.evaluate_character_threat_without_perception_fuzz(
            armed_candidate, false, true );
    const int perception_factor = rng( -10, 10 ) *
                                  std::max( 20 - evaluator.get_per(), 0 );
    const float expected_wrapped = std::min(
                                       deterministic_threat + deterministic_threat *
                                       perception_factor / 1000.0f,
                                       NPC_CHARACTER_DANGER_MAX );
    CHECK( wrapped_threat == Approx( expected_wrapped ) );
    CHECK( rng_get_engine() == wrapped_engine );

    armed_candidate.set_all_parts_hp_cur( 1 );
    const float wounded_threat = evaluator.evaluate_character_threat_without_perception_fuzz(
                                     armed_candidate, false, true );
    CHECK( wounded_threat < armed_threat );
}

TEST_CASE( "npc_extracts_weapon_from_wielded_container", "[npc_ai]" )
{
    g->faction_manager_ptr->create_if_needed();

    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    Character &player_character = get_player_character();
    point five_tiles_south = {0, 5};
    npc &hostile = spawn_npc( player_character.pos_bub().xy() + five_tiles_south, "thug" );
    hostile.clear_worn();
    hostile.invalidate_crafting_inventory();
    hostile.remove_weapon();
    hostile.clear_mutations();
    hostile.set_body();
    hostile.mutation_category_level.clear();
    hostile.clear_bionics();
    REQUIRE( rl_dist( player_character.pos_bub(), hostile.pos_bub() ) >= 4 );
    hostile.set_attitude( NPCATT_KILL );
    hostile.name = "Enemy NPC";

    // Wield a non-melee container with a melee weapon inside
    item backpack( itype_debug_backpack );
    backpack.force_insert_item( item( itype_bat ), pocket_type::CONTAINER );
    REQUIRE( !backpack.empty() );
    hostile.set_wielded_item( backpack );
    REQUIRE( hostile.get_wielded_item() );
    REQUIRE( !hostile.get_wielded_item()->is_melee() );

    // Trigger danger awareness so the NPC considers switching weapons
    arm_shooter( player_character, itype_M24 );
    hostile.regen_ai_cache();
    CHECK( hostile.danger_assessment() > 1.0f );

    // evaluate_best_weapon should find the bat inside the backpack
    item *best = hostile.evaluate_best_weapon();
    item_location wielded = hostile.get_wielded_item();
    CHECK( best != wielded.get_item() );
    CHECK( best->typeId() == itype_bat );

    // wield_better_weapon should extract the bat and wield it
    hostile.wield_better_weapon();
    REQUIRE( hostile.get_wielded_item() );
    CHECK( hostile.get_wielded_item()->typeId() == itype_bat );

    // The backpack should no longer be wielded
    CHECK( hostile.get_wielded_item()->typeId() != itype_debug_backpack );
}

TEST_CASE( "npc_needs_bt_diagnostic_during_move", "[npc][behavior]" )
{
    // RAII: save and restore debug globals so later tests are unaffected
    restore_on_out_of_scope<bool> restore_debug( debug_mode );
    restore_on_out_of_scope<std::unordered_set<debugmode::debug_filter>>
            restore_filters( debugmode::enabled_filters );

    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy );

    // Make NPC hungry with food available
    guy.set_hunger( 500 );
    guy.set_stored_kcal( 1000 );
    guy.i_add( item( itype_sandwich_cheese_grilled ) );

    SECTION( "filter enabled - BT goal appears in messages" ) {
        debug_mode = true;
        debugmode::enabled_filters.clear();
        debugmode::enabled_filters.emplace( debugmode::DF_NPC_NEEDS );

        Messages::clear_messages();
        guy.set_moves( 100 );
        guy.move();

        const auto msgs = Messages::recent_messages( 100 );
        bool found_bt_msg = false;
        for( const auto &msg : msgs ) {
            if( msg.second.find( "BT needs goal" ) != std::string::npos ) {
                found_bt_msg = true;
                CHECK( msg.second.find( "eat_food" ) != std::string::npos );
                // Convergence: legacy need should appear in the same message
                CHECK( msg.second.find( "need_food" ) != std::string::npos );
                break;
            }
        }
        CHECK( found_bt_msg );
    }

    SECTION( "filter absent - no BT evaluation" ) {
        debug_mode = true;
        debugmode::enabled_filters.clear();
        // DF_NPC_NEEDS deliberately NOT added

        Messages::clear_messages();
        guy.set_moves( 100 );
        guy.move();

        const auto msgs = Messages::recent_messages( 100 );
        for( const auto &msg : msgs ) {
            CHECK( msg.second.find( "BT needs goal" ) == std::string::npos );
        }
    }
}

TEST_CASE( "npc_eats_food_with_harmless_iuse", "[npc][food]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy );

    // Make NPC hungry enough that rate_food scores positively
    guy.set_hunger( 300 );
    guy.set_stored_kcal( 5000 );
    guy.set_thirst( 0 );

    // Items with use_methods that NPCs SHOULD eat:
    SECTION( "eats honeycomb" ) {
        // harmless iuse -- spawns wax, good nutrition
        guy.i_add( item( itype_honeycomb ) );
        CHECK( guy.consume_food() );
    }

    SECTION( "eats weed brownies" ) {
        // WEED_CAKE iuse -- small debuff, but edible food
        guy.i_add( item( itype_space_cake ) );
        CHECK( guy.consume_food() );
    }

    // Items without use_methods that are still rejected by other checks:
    SECTION( "refuses raw meat" ) {
        // parasites field -- caught by parasites check, not use_methods
        guy.i_add( item( itype_meat ) );
        CHECK_FALSE( guy.consume_food() );
    }

    // Items with use_methods that NPCs should NOT eat:
    SECTION( "refuses tainted meat" ) {
        // POISON iuse -- zed meat, tainted organs
        guy.i_add( item( itype_meat_tainted ) );
        CHECK_FALSE( guy.consume_food() );
    }

    SECTION( "refuses marloss berry" ) {
        // MARLOSS and MYCUS_OK flags -- fungal transformation
        guy.i_add( item( itype_marloss_berry ) );
        CHECK_FALSE( guy.consume_food() );
    }

    SECTION( "refuses marloss gel" ) {
        // MARLOSS flag -- fungal transformation, no MYCUS_OK flag
        guy.i_add( item( itype_marloss_gel ) );
        CHECK_FALSE( guy.consume_food() );
    }

    SECTION( "refuses mutagen" ) {
        // consume_drug iuse, MED type -- player-controlled mutation
        guy.i_add( item( itype_mutagen ) );
        CHECK_FALSE( guy.consume_food() );
    }

    SECTION( "saprovore eats tainted meat" ) {
        // Saprovore mutation allows eating parasitic/tainted food
        guy.set_mutation( trait_SAPROVORE );
        guy.i_add( item( itype_meat_tainted ) );
        CHECK( guy.consume_food() );
    }

    SECTION( "saprovore eats raw meat" ) {
        guy.set_mutation( trait_SAPROVORE );
        guy.i_add( item( itype_meat ) );
        CHECK( guy.consume_food() );
    }
}

TEST_CASE( "npc_no_food_mod_suppresses_complaints", "[npc][needs]" )
{
    clear_map_without_vision();
    avatar &player_character = get_avatar();
    clear_avatar();
    npc &guy = spawn_npc( player_character.pos_bub().xy() + point::east, "test_talker" );
    set_time( calendar::turn_zero + 12_hours );
    clear_character( guy );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_fac( faction_your_followers );

    guy.set_hunger( 300 );   // well above NPC_HUNGER_COMPLAIN (160)
    guy.set_thirst( 200 );   // well above NPC_THIRST_COMPLAIN (80)

    // Assert the exact preconditions that npc::complain() checks
    REQUIRE( guy.is_player_ally() );
    REQUIRE( get_player_view().sees( get_map(), guy ) );

    SECTION( "with NO_NPC_FOOD, no hunger/thirst complaints" ) {
        override_option no_food( "NO_NPC_FOOD", "true" );
        REQUIRE_FALSE( guy.needs_food() );
        CHECK_FALSE( guy.complain() );
    }

    SECTION( "without NO_NPC_FOOD, hunger complaint fires" ) {
        override_option food_on( "NO_NPC_FOOD", "false" );
        REQUIRE( guy.needs_food() );
        CHECK( guy.complain() );
    }
}

TEST_CASE( "npc_saprovore_eats_rotten_food", "[npc][food]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy );
    guy.set_hunger( 300 );
    guy.set_stored_kcal( 5000 );
    guy.set_thirst( 0 );

    item rotten_meat( itype_meat_cooked );
    rotten_meat.set_relative_rot( 1.01 );
    REQUIRE( rotten_meat.get_relative_rot() >= 1.0 );

    SECTION( "normal NPC refuses rotten food" ) {
        guy.i_add( rotten_meat );
        CHECK_FALSE( guy.consume_food() );
    }

    SECTION( "saprovore eats rotten food" ) {
        guy.set_mutation( trait_SAPROVORE );
        guy.i_add( rotten_meat );
        CHECK( guy.consume_food() );
    }

    SECTION( "saprophage eats rotten food" ) {
        guy.set_mutation( trait_SAPROPHAGE );
        guy.i_add( rotten_meat );
        CHECK( guy.consume_food() );
    }
}

// npc_action enum values (npc_noop, npc_undecided, etc.) are defined in
// npcmove.cpp, not exposed in a header. Tests assert NPC state changes
// (worn items, position) rather than return codes.
TEST_CASE( "npc_warmth_response_in_address_needs", "[npc]" )
{
    clear_map_without_vision();
    calendar::turn = calendar::start_of_cataclysm;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    SECTION( "freezing NPC with sweater wears it" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running );

        guy.i_add( item( itype_sweater ) );
        REQUIRE( !guy.is_wearing( itype_sweater ) );

        guy.address_needs( 0 );

        CHECK( guy.is_wearing( itype_sweater ) );
    }

    SECTION( "freezing NPC outdoors moves to adjacent indoor tile" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running );

        map &here = get_map();
        tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.ter_set( adj, ter_t_floor );

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == adj );
    }

    SECTION( "prefers wearing clothes over taking shelter" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );

        map &here = get_map();
        tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.ter_set( adj, ter_t_floor );

        guy.i_add( item( itype_sweater ) );
        const tripoint_bub_ms original_pos = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( guy.pos_bub() == original_pos );
    }

    SECTION( "warm NPC ignores warmth response" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) != behavior::status_t::running );

        guy.i_add( item( itype_sweater ) );

        guy.address_needs( 0 );

        CHECK( !guy.is_wearing( itype_sweater ) );
    }

    SECTION( "shelter blocked by danger gate" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );

        map &here = get_map();
        tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.ter_set( adj, ter_t_floor );

        const tripoint_bub_ms original_pos = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.pos_bub() == original_pos );
    }

    SECTION( "no warmth items and no shelter falls through" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );

        const tripoint_bub_ms original_pos = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == original_pos );
        CHECK( !guy.is_wearing( itype_sweater ) );
    }

    SECTION( "fire supplies do not block shelter" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );

        map &here = get_map();
        tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.ter_set( adj, ter_t_floor );

        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        here.furn_set( guy.pos_bub() + point::west, furn_f_firering );
        here.build_map_cache( 0 );
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.can_make_fire( "" ) == behavior::status_t::running );

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == adj );
    }

    SECTION( "freezing NPC wears clothes during combat retreat" ) {
        // Wearing fires even when address_needs() is called from
        // move_away_from() with elevated danger. The NPC spends one
        // turn wearing the item instead of fleeing. Accepted trade-off:
        // hypothermia kills reliably, losing one retreat turn usually
        // does not.
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.i_add( item( itype_sweater ) );

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.is_wearing( itype_sweater ) );
    }
}

TEST_CASE( "npc_bodytemp_updates_during_turn", "[npc][needs]" )
{
    clear_map_without_vision();
    weather_manager &weather = get_weather();
    weather.temperature = units::from_fahrenheit( 0 );
    weather.clear_temp_cache();

    SECTION( "throttle blocks bodytemp before 10-second boundary" ) {
        // once_every(10s) fires when (turn - turn_zero) % 10s == 0.
        // 3 seconds is non-aligned, so the throttle should block.
        calendar::turn = calendar::turn_zero + 3_seconds;
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );

        guy.npc_update_body();

        for( const bodypart_id &bp : guy.get_all_body_parts() ) {
            CHECK( guy.get_part_temp_conv( bp ) == BODYTEMP_NORM );
        }
    }

    SECTION( "bodytemp decreases after 10-second boundary in freezing weather" ) {
        calendar::turn = calendar::turn_zero + 10_seconds;
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );

        guy.npc_update_body();

        bool any_cooled = false;
        for( const bodypart_id &bp : guy.get_all_body_parts() ) {
            if( guy.get_part_temp_conv( bp ) < BODYTEMP_NORM ) {
                any_cooled = true;
                break;
            }
        }
        CHECK( any_cooled );
    }

    SECTION( "wetness updated via effect_wet" ) {
        calendar::turn = calendar::turn_zero + 10_seconds;
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        const bodypart_id bp_torso( "torso" );
        guy.set_part_wetness( bp_torso, guy.get_part_drench_capacity( bp_torso ) );

        guy.npc_update_body();

        // update_body_wetness adds effect_wet deterministically when wetness > 0
        CHECK( guy.has_effect( effect_wet, bp_torso ) );
    }

    SECTION( "on_load catch-up recomputes bodytemp" ) {
        weather.temperature = units::from_fahrenheit( 0 );
        weather.clear_temp_cache();
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );

        on_load_test( guy, 0_seconds, 30_minutes );

        bool any_cooled = false;
        for( const bodypart_id &bp : guy.get_all_body_parts() ) {
            if( guy.get_part_temp_conv( bp ) < BODYTEMP_NORM ) {
                any_cooled = true;
                break;
            }
        }
        CHECK( any_cooled );
    }
}

TEST_CASE( "npc_camp_water_through_stomach", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_without_vision();
    get_player_character().camps.clear();
    map &m = get_map();
    // Use mid-map position so NPC and camp share the same OMT regardless
    // of where the map's absolute origin falls.
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    const tripoint_abs_ms zone_loc = m.get_abs( mid );
    REQUIRE( m.inbounds( zone_loc ) );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_FOOD, your_fac, {}, "food" );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_STORAGE, your_fac, {}, "storage" );
    faction *camp_faction = get_player_character().get_faction();
    const tripoint_abs_omt this_omt = project_to<coords::omt>( zone_loc );
    m.add_camp( this_omt, "faction_camp" );
    std::optional<basecamp *> bcp = overmap_buffer.find_camp( this_omt.xy() );
    REQUIRE( !!bcp );
    basecamp *test_camp = *bcp;
    test_camp->define_camp( this_omt, "faction_base_bare_bones_NPC_camp_0", false );
    test_camp->set_owner( your_fac );
    REQUIRE( test_camp->has_water() );

    // Spawn NPC at mid-map so it's in the same OMT as the camp
    npc &guy = spawn_npc( mid.xy(), "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.stomach.empty();
    guy.guts.empty();
    guy.set_hunger( 0 );
    camp_faction->empty_food_supply();

    SECTION( "camp water enters stomach, NPC-facing thirst drops" ) {
        guy.set_thirst( 200 );
        REQUIRE( guy.get_thirst() > 40 );

        CHECK( guy.consume_food_from_camp() );
        CHECK( guy.stomach.get_water() > 0_ml );
        CHECK( guy.get_thirst() < 200 );
    }

    SECTION( "intake capped at stomach capacity" ) {
        // Pre-fill stomach near capacity, leaving only 50ml room
        const units::volume room = guy.stomach.stomach_remaining( guy );
        if( room > 50_ml ) {
            guy.stomach.ingest( { room - 50_ml, 0_ml, {} } );
        }
        guy.set_thirst( 800 );

        guy.consume_food_from_camp();

        CHECK( guy.stomach.contains() <= guy.stomach.capacity( guy ) );
    }

    SECTION( "full stomach does not waste turn" ) {
        // Fill stomach to capacity
        const units::volume room = guy.stomach.stomach_remaining( guy );
        guy.stomach.ingest( { room, 0_ml, {} } );
        // Raw thirst must exceed 40 + capacity/5 so NPC-facing thirst
        // still passes the > 40 gate despite stomach water subtraction.
        guy.set_thirst( 600 );
        REQUIRE( guy.get_thirst() > 40 );

        CHECK_FALSE( guy.consume_food_from_camp() );
    }

    SECTION( "calorie-deficit NPC eats camp food even when short-term hunger is zero" ) {
        // Stock the camp larder with 50 kcal of food.
        camp_faction->debug_food_supply().emplace_back( calendar::turn_zero, nutrients{} );
        camp_faction->debug_food_supply().back().second.calories = 50 * 1000;
        REQUIRE( camp_faction->food_supply().kcal() >= 50 );

        // NPC has severe calorie deficit but no short-term hunger.
        guy.set_stored_kcal( 1000 );
        guy.set_hunger( 0 );
        REQUIRE( guy.has_calorie_deficit() );
        REQUIRE( guy.get_hunger() <= 0 );

        REQUIRE( guy.consume_food_from_camp( npc::consume_filter::food_only ) );
        finish_meal( guy );
        CHECK( camp_faction->food_supply().kcal() < 50 );
    }
}

static basecamp &place_camp( const tripoint_bub_ms &at, const faction_id &owner, const int kcal )
{
    map &m = get_map();
    const tripoint_abs_ms zone_loc = m.get_abs( at );
    REQUIRE( m.inbounds( zone_loc ) );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_FOOD, owner, {}, "food" );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_STORAGE, owner, {}, "storage" );
    const tripoint_abs_omt omt = project_to<coords::omt>( zone_loc );
    m.add_camp( omt, "faction_camp" );
    std::optional<basecamp *> bcp = overmap_buffer.find_camp( omt.xy() );
    REQUIRE( !!bcp );
    ( *bcp )->define_camp( omt, "faction_base_bare_bones_NPC_camp_0", false );
    ( *bcp )->set_owner( owner );
    REQUIRE( ( *bcp )->camp_omt_pos() == omt );
    faction *fac = g->faction_manager_ptr->get( owner );
    fac->empty_food_supply();
    fac->debug_food_supply().emplace_back( calendar::turn_zero, nutrients{} );
    fac->debug_food_supply().back().second.calories = kcal * 1000;
    REQUIRE( fac->food_supply().kcal() == kcal );
    return **bcp;
}

// earlier tests' NPCs drop cash where they stood when the map is cleared
static void clear_dropped_cash( const tripoint_bub_ms &at )
{
    for( const tripoint_bub_ms &p : get_map().points_in_radius( at, 1 ) ) {
        get_map().i_clear( p );
    }
}

// hungry follower next to leader, so only a camp meal can draw it away
static npc &spawn_camp_eater( const tripoint_bub_ms &at )
{
    get_avatar().setpos( get_map(), at + tripoint::east );
    npc &guy = spawn_npc( at.xy(), "test_talker" );
    clear_character( guy, true );
    // clear_character moves it away from the leader
    guy.setpos( get_map(), at );
    REQUIRE( rl_dist( guy.pos_bub(), get_avatar().pos_bub() ) == 1 );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.rules.set_flag( ally_rule::follow_close );
    clear_dropped_cash( at );
    guy.stomach.empty();
    guy.guts.empty();
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    REQUIRE( guy.has_calorie_deficit() );
    return guy;
}

TEST_CASE( "camp_meal_refused_reports_no_consumption", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    const basecamp &camp = place_camp( mid, your_fac, 500 );
    const faction &camp_faction = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    get_map().build_map_cache( 0 );

    GIVEN( "hungry NPC whose stomach has no room left" ) {
        guy.stomach.ingest( { guy.stomach.stomach_remaining( guy ), 0_ml, {} } );
        REQUIRE( guy.stomach.stomach_remaining( guy ) <= 0_ml );
        const int larder = camp_faction.food_supply().kcal();
        WHEN( "asks the camp for a meal" ) {
            guy.set_moves( 100 );
            const bool ate = guy.consume_food_from_camp( npc::consume_filter::food_only );
            THEN( "nothing reported eaten, larder untouched" ) {
                CHECK_FALSE( ate );
                CHECK( camp_faction.food_supply().kcal() == larder );
            }
        }
        WHEN( "it takes its turns" ) {
            for( int turn = 0; turn < 3; ++turn ) {
                run_npc_turn( guy );
            }
            THEN( "it's not stuck on a meal it can't eat" ) {
                CHECK( guy.get_committed_goal() != "eat_food" );
                CHECK( camp_faction.food_supply().kcal() == larder );
            }
        }
    }
    GIVEN( "underweight NPC that ate a meal, stomach short of full" ) {
        nutrients eaten;
        eaten.calories = 300 * 1000;
        guy.stomach.ingest( { 0_ml, guy.stomach.capacity( guy ) * 3 / 5, eaten } );
        guy.update_stomach( calendar::turn, calendar::turn );
        nutrients portion;
        portion.calories = 500 * 1000;
        REQUIRE( guy.will_eat( camp.make_fake_food( portion ) ).success() );
        REQUIRE_FALSE( guy.intake_fits( npc::need_goal_id::eat_food ) );
        const int larder = camp_faction.food_supply().kcal();
        WHEN( "asks the camp for a meal" ) {
            guy.set_moves( 100 );
            const bool ate = guy.consume_food_from_camp();
            THEN( "no meal starts, larder untouched" ) {
                CHECK_FALSE( ate );
                CHECK( guy.activity.id() != ACT_CAMP_MEAL );
                CHECK( camp_faction.food_supply().kcal() == larder );
            }
        }
        WHEN( "it takes its turns" ) {
            bool started = false;
            for( int turn = 0; turn < 10; ++turn ) {
                run_npc_turn( guy );
                started = started || guy.activity.id() == ACT_CAMP_MEAL;
            }
            THEN( "no camp meal starts that would eat nothing" ) {
                CHECK_FALSE( started );
                CHECK( camp_faction.food_supply().kcal() == larder );
            }
        }
    }
    GIVEN( "hungry NPC whose diet refuses fresh food" ) {
        guy.set_mutation( trait_SAPROPHAGE );
        const int larder = camp_faction.food_supply().kcal();
        WHEN( "asks the camp for a meal" ) {
            guy.set_moves( 100 );
            const bool ate = guy.consume_food_from_camp( npc::consume_filter::food_only );
            THEN( "nothing reported eaten, larder untouched" ) {
                CHECK_FALSE( ate );
                CHECK( camp_faction.food_supply().kcal() == larder );
                CHECK( guy.get_moves() == 100 );
            }
        }
    }
}

TEST_CASE( "camp_meal_short_of_healthy_calories_is_eaten", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    place_camp( mid, your_fac, 2000 );
    const faction &own = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    // under camp's meal line, above food worth fetching
    guy.set_stored_kcal( guy.get_healthy_kcal() * 17 / 20 );
    guy.set_hunger( 30 );
    REQUIRE_FALSE( guy.intake_useful( npc::need_goal_id::eat_food ) );
    get_map().build_map_cache( 0 );

    WHEN( "asks the camp for a meal" ) {
        guy.set_moves( 100 );
        REQUIRE( guy.consume_food_from_camp( npc::consume_filter::food_only ) );
        finish_meal( guy );
        THEN( "meal it started is eaten" ) {
            CHECK( own.food_supply().kcal() < 2000 );
            CHECK( guy.stomach.get_calories() > 0 );
        }
    }
}

TEST_CASE( "camp_feeds_a_hungry_npc_at_healthy_weight", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    place_camp( mid, your_fac, 2000 );
    const faction &own = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    REQUIRE_FALSE( guy.has_calorie_deficit() );
    guy.set_hunger( 100 );
    get_map().build_map_cache( 0 );

    WHEN( "asks the camp for a meal" ) {
        guy.set_moves( 100 );
        const bool ate = guy.consume_food_from_camp( npc::consume_filter::food_only );
        THEN( "meal's worth comes out of the larder" ) {
            REQUIRE( ate );
            finish_meal( guy );
            CHECK( own.food_supply().kcal() == 1500 );
            CHECK( guy.stomach.contains() > 0_ml );
        }
    }
}

TEST_CASE( "camp_meal_and_water_take_their_time", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    basecamp &camp = place_camp( mid, your_fac, 500 );
    REQUIRE( camp.has_water() );
    npc &guy = spawn_camp_eater( mid );
    get_map().build_map_cache( 0 );

    SECTION( "a meal" ) {
        const faction &own = *g->faction_manager_ptr->get( your_fac );
        guy.set_moves( 100 );
        REQUIRE( guy.consume_food_from_camp( npc::consume_filter::food_only ) );
        THEN( "it's a timed activity, larder pays when it ends" ) {
            REQUIRE( guy.activity.id() == ACT_CAMP_MEAL );
            CHECK( guy.get_moves() == 100 );
            CHECK( own.food_supply().kcal() == 500 );
            const int moves_total = guy.activity.moves_total;
            finish_meal( guy );
            CHECK( guy.stomach.contains() > 0_ml );
            nutrients portion;
            portion.calories = ( 500 - own.food_supply().kcal() ) * 1000;
            REQUIRE( portion.kcal() > 0 );
            CHECK( moves_total == to_moves<int>( guy.get_consume_time( camp.make_fake_food( portion ) ) ) );
        }
        THEN( "cancelled meal takes nothing from larder" ) {
            guy.cancel_activity();
            CHECK( own.food_supply().calories == 500 * 1000 );
            CHECK( guy.stomach.contains() == 0_ml );
        }
    }
    SECTION( "sip of water" ) {
        guy.set_thirst( 200 );
        guy.set_moves( 100 );
        REQUIRE( guy.consume_food_from_camp( npc::consume_filter::drink_only ) );
        CHECK( guy.stomach.get_water() == guy.sip_of_water() );
        CHECK( guy.get_moves() == 100 - to_moves<int>( 1_turns ) );
    }
}

TEST_CASE( "camp_water_waits_while_the_leader_is_away", "[npc][needs][camp][obligation]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    basecamp &camp = place_camp( mid, your_fac, 500 );
    REQUIRE( camp.has_water() );
    npc &guy = spawn_camp_eater( mid );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    get_avatar().setpos( get_map(), mid + tripoint( 12, 0, 0 ) );
    REQUIRE( guy.obligation_reach() );
    REQUIRE_FALSE( guy.obligation_reach()->contains( guy.pos_abs() ) );
    get_map().build_map_cache( 0 );
    behavior::character_oracle_t oracle( &guy );

    WHEN( "it's thirsty" ) {
        guy.set_thirst( 600 );
        guy.set_moves( 100 );
        THEN( "camp water is stay outside the spacing; no sip" ) {
            CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::failure );
            CHECK( guy.execute_need_goal( "drink_water" ) != npc::need_result::satisfied );
            CHECK( guy.stomach.get_water() == 0_ml );
        }
    }
    WHEN( "it's thirsty past insisting" ) {
        guy.set_thirst( 850 );
        guy.set_moves( 100 );
        THEN( "it sips camp water" ) {
            CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::running );
            CHECK( guy.execute_need_goal( "drink_water" ) == npc::need_result::satisfied );
            CHECK( guy.stomach.get_water() > 0_ml );
        }
    }
}

TEST_CASE( "camp_meal_eater_answers_at_the_next_decision", "[npc][needs][camp][obligation]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    place_camp( mid, your_fac, 2000 );
    const faction &own = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    // routine meal at a healthy weight: no need presses past an order or danger
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_hunger( 300 );
    guy.set_sleepiness( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    map &here = get_map();
    here.build_map_cache( 0 );
    // idle care pass runs on one turn in three, at random
    run_npc_turns( guy, 40, []( const npc & n ) {
        return n.activity.id() == ACT_CAMP_MEAL;
    } );
    REQUIRE( guy.activity.id() == ACT_CAMP_MEAL );
    REQUIRE( guy.activity.moves_left > 2 * guy.get_speed() );
    const auto meal_in_backlog = []( const npc & n ) {
        return std::any_of( n.backlog.begin(), n.backlog.end(), []( const player_activity & act ) {
            return act.id() == ACT_CAMP_MEAL;
        } );
    };

    WHEN( "it is told to go somewhere" ) {
        const tripoint_bub_ms order = mid + tripoint( -4, 0, 0 );
        guy.goto_to_this_pos = here.get_abs( order );
        const tripoint_bub_ms before = guy.pos_bub();
        run_npc_turn( guy );
        THEN( "meal dropped at next decision, larder keeps it" ) {
            CHECK( guy.activity.id() != ACT_CAMP_MEAL );
            CHECK_FALSE( meal_in_backlog( guy ) );
            CHECK( guy.get_committed_goal() == "goto_ordered_position" );
            CHECK( own.food_supply().calories == 2000 * 1000 );
            AND_THEN( "on its way the turn after" ) {
                run_npc_turn( guy );
                CHECK( guy.pos_bub() != before );
            }
        }
    }
    WHEN( "a hulk steps up to it" ) {
        guy.rules.engagement = combat_engagement::ALL;
        REQUIRE( g->place_critter_at( mon_zombie_hulk, guy.pos_bub() + tripoint( 2, 0, 0 ) ) !=
                 nullptr );
        here.build_map_cache( 0 );
        run_npc_turn( guy );
        THEN( "meal dropped at next decision, larder keeps it" ) {
            CHECK( guy.activity.id() != ACT_CAMP_MEAL );
            CHECK_FALSE( meal_in_backlog( guy ) );
            CHECK( own.food_supply().calories == 2000 * 1000 );
        }
    }
}

TEST_CASE( "camp_meal_survives_a_save_mid_meal", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    place_camp( mid, your_fac, 2000 );
    const faction &own = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    guy.set_hunger( 300 );
    REQUIRE( guy.consume_food_from_camp( npc::consume_filter::food_only ) );
    REQUIRE( guy.activity.id() == ACT_CAMP_MEAL );
    guy.set_moves( 100 );
    guy.activity.do_turn( guy );
    const int left = guy.activity.moves_left;
    REQUIRE( left > 0 );

    std::ostringstream os;
    JsonOut jsout( os );
    guy.serialize( jsout );
    guy.cancel_activity();
    REQUIRE( own.food_supply().calories == 2000 * 1000 );
    guy.setID( character_id(), true );
    guy.deserialize( json_loader::from_string( os.str() ).get_object() );

    THEN( "meal resumes where it stopped, larder pays once when it ends" ) {
        REQUIRE( guy.activity.id() == ACT_CAMP_MEAL );
        CHECK( guy.activity.moves_left == left );
        CHECK( own.food_supply().calories == 2000 * 1000 );
        finish_meal( guy );
        CHECK( own.food_supply().kcal() < 2000 );
        CHECK( guy.stomach.contains() > 0_ml );
    }
}

TEST_CASE( "meal_from_carried_food_survives_a_save_mid_meal", "[npc][needs][food]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    npc &guy = spawn_camp_eater( mid );
    guy.set_hunger( 300 );
    const auto is_sandwich = []( const item & it ) {
        return it.typeId() == itype_sandwich_cheese_grilled;
    };
    const auto save_and_load = [&guy]() {
        std::ostringstream os;
        JsonOut jsout( os );
        guy.serialize( jsout );
        guy.cancel_activity();
        guy.setID( character_id(), true );
        guy.deserialize( json_loader::from_string( os.str() ).get_object() );
    };
    // held, not packed: the load finds a wielded item again
    item sandwich( itype_sandwich_cheese_grilled );
    REQUIRE( guy.wield( sandwich ) );
    get_map().build_map_cache( 0 );
    REQUIRE( guy.start_eating( guy.get_wielded_item() ) );
    REQUIRE( guy.activity.id() == ACT_CONSUME );
    guy.set_moves( 100 );
    guy.activity.do_turn( guy );
    const int left = guy.activity.moves_left;
    REQUIRE( left > 0 );

    WHEN( "it's saved and loaded mid-meal" ) {
        save_and_load();
        THEN( "it resumes the meal and eats the sandwich once" ) {
            REQUIRE( guy.activity.id() == ACT_CONSUME );
            CHECK( guy.activity.moves_left == left );
            CHECK( guy.stomach.get_calories() == 0 );
            finish_meal( guy );
            CHECK( guy.items_with( is_sandwich ).empty() );
            CHECK( guy.stomach.get_calories() > 0 );
        }
    }
    WHEN( "sandwich is gone when the game is loaded" ) {
        guy.remove_items_with( is_sandwich );
        save_and_load();
        run_npc_turn( guy );
        THEN( "meal ends, nothing is eaten" ) {
            CHECK_FALSE( guy.is_eating() );
            CHECK( guy.stomach.get_calories() == 0 );
        }
    }
    WHEN( "sandwich is taken while it eats" ) {
        guy.remove_items_with( is_sandwich );
        run_npc_turn( guy );
        THEN( "meal ends, nothing is eaten" ) {
            CHECK_FALSE( guy.is_eating() );
            CHECK( guy.stomach.get_calories() == 0 );
        }
    }
}

TEST_CASE( "meal_claimed_while_it_is_eaten_is_left_alone", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_stored_kcal( guy.get_healthy_kcal() / 2 );
    guy.stomach.empty();
    guy.guts.empty();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + tripoint::east;
    item &sandwich = here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
    REQUIRE( guy.consume_food_at( item_location( map_cursor( adj ), &sandwich ) ) );
    REQUIRE( guy.activity.id() == ACT_CONSUME );
    on_out_of_scope release( []() {
        get_craft_reservations().clear();
    } );
    const auto nothing_eaten = [&]() {
        finish_meal( guy );
        CHECK( here.i_at( adj ).size() == 1 );
        CHECK( guy.stomach.get_calories() == 0 );
    };

    WHEN( "nothing changes" ) {
        THEN( "eaten when the meal ends" ) {
            finish_meal( guy );
            CHECK( here.i_at( adj ).empty() );
            CHECK( guy.stomach.get_calories() > 0 );
        }
    }
    WHEN( "a craft reserves it" ) {
        craft_reservation_index::record rec;
        rec.craft_uid = 77000 + sandwich.uid().get_value();
        rec.provider_item_uids.push_back( sandwich.uid().get_value() );
        rec.expires_at = calendar::turn + 1_hours;
        get_craft_reservations().set( rec );
        THEN( "nothing eaten" ) {
            nothing_eaten();
        }
    }
    WHEN( "another faction claims it" ) {
        sandwich.set_owner( faction_debuggers );
        THEN( "nothing eaten" ) {
            nothing_eaten();
        }
    }
}

// settled follower beside the leader with a backpack: whatever the test adds is its only supply
static npc &spawn_supplied_follower( const tripoint_bub_ms &at )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    get_avatar().setpos( get_map(), at + tripoint::east );
    npc &guy = spawn_npc( at.xy(), "test_talker" );
    clear_character( guy, true );
    // clear_character moves it away from the leader
    guy.setpos( get_map(), at );
    REQUIRE( rl_dist( guy.pos_bub(), get_avatar().pos_bub() ) == 1 );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.rules.set_flag( ally_rule::follow_close );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.stomach.empty();
    guy.guts.empty();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    clear_dropped_cash( at );
    get_map().build_map_cache( 0 );
    return guy;
}

TEST_CASE( "reserved_drink_is_not_a_water_source", "[npc][needs][water]" )
{
    npc &guy = spawn_supplied_follower( tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_thirst( 600 );
    item bottle( itype_bottle_plastic );
    REQUIRE( bottle.put_in( item( itype_water_clean, calendar::turn, 2 ),
                            pocket_type::CONTAINER ).success() );
    item_location held = guy.i_add( bottle );
    REQUIRE( held );
    REQUIRE( held->num_item_stacks() == 1 );
    item_location water( held, &held->only_item() );
    behavior::character_oracle_t oracle( &guy );
    behavior::tree decision;
    decision.add( &behavior_node_t_npc_decision.obj() );

    GIVEN( "water is free to use" ) {
        CHECK( oracle.has_water( "" ) == behavior::status_t::running );
        CHECK( decision.tick( &oracle ) == "drink_water" );
    }
    GIVEN( "a craft has reserved the water" ) {
        craft_reservation_index::record rec;
        rec.craft_uid = 77000 + water->uid().get_value();
        rec.provider_item_uids.push_back( water->uid().get_value() );
        rec.expires_at = calendar::turn + 1_hours;
        get_craft_reservations().set( rec );
        REQUIRE( get_craft_reservations().is_reserved_uid( water->uid().get_value() ) );
        on_out_of_scope release( []() {
            get_craft_reservations().clear();
        } );
        THEN( "it's no water source" ) {
            CHECK( oracle.has_water( "" ) == behavior::status_t::failure );
            CHECK( decision.tick( &oracle ) != "drink_water" );
        }
        THEN( "a turn leaves it untouched" ) {
            run_npc_turn( guy );
            CHECK( water->charges == 2 );
            CHECK( guy.stomach.get_water() == 0_ml );
        }
    }
}

TEST_CASE( "unacceptable_food_is_not_a_food_source", "[npc][needs]" )
{
    npc &guy = spawn_supplied_follower( tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_stored_kcal( 1000 );
    REQUIRE( guy.has_calorie_deficit() );
    item_location meat = guy.i_add( item( itype_meat_cooked ) );
    REQUIRE( meat );
    REQUIRE( guy.has_item( *meat ) );
    behavior::character_oracle_t oracle( &guy );
    behavior::tree decision;
    decision.add( &behavior_node_t_npc_decision.obj() );

    GIVEN( "NPC eats meat" ) {
        REQUIRE( guy.will_eat( *meat ).success() );
        CHECK( oracle.has_food( "" ) == behavior::status_t::running );
        CHECK( decision.tick( &oracle ) == "eat_food" );
    }
    GIVEN( "NPC is a vegetarian" ) {
        guy.set_mutation( trait_VEGETARIAN );
        REQUIRE_FALSE( guy.will_eat( *meat ).success() );
        THEN( "it's no food source" ) {
            CHECK( oracle.has_food( "" ) == behavior::status_t::failure );
            CHECK( decision.tick( &oracle ) != "eat_food" );
        }
        THEN( "a turn leaves it untouched" ) {
            run_npc_turn( guy );
            CHECK( guy.has_item( *meat ) );
            CHECK( guy.stomach.get_calories() == 0 );
        }
    }
}

TEST_CASE( "terrain_drink_spends_moves", "[npc][needs][water]" )
{
    npc &guy = spawn_supplied_follower( tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_thirst( 600 );
    map &here = get_map();
    const tripoint_bub_ms water = guy.pos_bub() + tripoint::south;
    here.ter_set( water, ter_t_water_sh );
    here.build_map_cache( 0 );

    // sip is one turn's drink at the rate a cup of water is drunk
    const item cup( itype_water_clean, calendar::turn, 1 );
    const units::volume sip = cup.volume() / to_seconds<int>( guy.get_consume_time( cup ) );
    REQUIRE( sip > 0_ml );
    REQUIRE( sip < cup.volume() );
    REQUIRE( guy.sip_of_water() == sip );
    const int turn = to_moves<int>( 1_turns );

    SECTION( "sip straight from the source costs one turn" ) {
        guy.set_moves( 100 );
        REQUIRE( guy.drink_from_water_source( water ) );
        CHECK( guy.stomach.get_water() == sip );
        CHECK( guy.get_moves() == 100 - turn );
    }
    SECTION( "through the executor, charged once" ) {
        guy.set_committed_goal_for_test( "drink_water" );
        guy.set_moves( 100 );
        REQUIRE( guy.execute_need_goal( "drink_water" ) == npc::need_result::satisfied );
        CHECK( guy.stomach.get_water() == sip );
        CHECK( guy.get_moves() == 100 - turn );
    }
    SECTION( "cost stays charged through a game turn" ) {
        guy.set_moves( 0 );
        run_npc_turn( guy );
        CHECK( guy.stomach.get_water() == sip );
        CHECK( guy.get_moves() == guy.get_speed() - turn );
    }
    SECTION( "fast NPC uses surplus for more sips in the same turn" ) {
        // off the hour, so the pause's hourly upkeep doesn't spend the surplus
        calendar::turn += 5_turns;
        // speed bonus is recalculated every turn, base speed is what lasts
        guy.set_speed_base( 250 );
        guy.set_moves( 0 );
        run_npc_turn( guy );
        const int speed = guy.get_speed();
        REQUIRE( speed > turn );
        const int sips = ( speed + turn - 1 ) / turn;
        CAPTURE( speed, sips );
        CHECK( guy.stomach.get_water() == sips * sip );
        CHECK( guy.get_moves() == speed - sips * turn );
    }
    SECTION( "bleeding drinker presses on its wound" ) {
        guy.add_effect( effect_bleed, 2_minutes, body_part_leg_l );
        const time_duration bleeding = guy.get_effect_dur( effect_bleed, body_part_leg_l );
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.stomach.get_water() == sip );
        CHECK( guy.get_moves() == 100 - turn );
        CHECK( guy.get_effect_dur( effect_bleed, body_part_leg_l ) < bleeding );
    }
}

TEST_CASE( "npc_dressing_spends_moves", "[npc][needs][temperature]" )
{
    npc &guy = spawn_supplied_follower( tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.set_all_parts_temp_cur( BODYTEMP_VERY_COLD );
    map &here = get_map();
    const int cost = guy.item_wear_cost( item( itype_sweater ) );
    REQUIRE( cost > 0 );

    SECTION( "from the pack" ) {
        REQUIRE( guy.i_add( item( itype_sweater ) ) );
        guy.set_moves( 100 );
        REQUIRE( guy.wear_warmest_item() );
        REQUIRE( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == 100 - cost );
    }
    SECTION( "from the ground" ) {
        const tripoint_bub_ms adj = guy.pos_bub() + tripoint::south;
        item &dropped = here.add_item_or_charges( adj, item( itype_sweater ) );
        here.build_map_cache( 0 );
        guy.set_moves( 100 );
        REQUIRE( guy.wear_item_at( item_location( map_cursor( adj ), &dropped ) ) );
        REQUIRE( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == 100 - cost );
    }
    SECTION( "through the executor, charged once" ) {
        REQUIRE( guy.i_add( item( itype_sweater ) ) );
        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.set_moves( 100 );
        const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        REQUIRE( ( result == npc::need_result::progressed || result == npc::need_result::satisfied ) );
        REQUIRE( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == 100 - cost );
    }
    SECTION( "debt is owed and repaid through a game turn before the next act" ) {
        REQUIRE( guy.i_add( item( itype_sweater ) ) );
        REQUIRE( cost > guy.get_speed() );
        guy.set_moves( 0 );
        run_npc_turn( guy );
        REQUIRE( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == guy.get_speed() - cost );
        const int owed = guy.get_moves();
        const tripoint_bub_ms before = guy.pos_bub();
        run_npc_turn( guy );
        THEN( "next turn only pays" ) {
            CHECK( guy.get_moves() == owed + guy.get_speed() );
            CHECK( guy.pos_bub() == before );
        }
    }
    SECTION( "failed wear charges nothing" ) {
        const tripoint_bub_ms adj = guy.pos_bub() + tripoint::south;
        item &plank = here.add_item_or_charges( adj, item( itype_2x4 ) );
        here.build_map_cache( 0 );
        guy.set_moves( 100 );
        CHECK_FALSE( guy.wear_item_at( item_location( map_cursor( adj ), &plank ) ) );
        CHECK( guy.get_moves() == 100 );
        CHECK( here.i_at( adj ).size() == 1 );
    }
}

TEST_CASE( "idle_camp_meal_is_eaten_turn_by_turn", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    basecamp &camp = place_camp( mid, your_fac, 2000 );
    const faction &own = *g->faction_manager_ptr->get( your_fac );
    npc &guy = spawn_camp_eater( mid );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_hunger( 100 );
    guy.set_sleepiness( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    get_map().build_map_cache( 0 );

    // idle care pass runs on one turn in three, at random
    run_npc_turns( guy, 40, []( const npc & n ) {
        return n.activity.id() == ACT_CAMP_MEAL;
    } );
    REQUIRE( guy.activity.id() == ACT_CAMP_MEAL );
    const int moves_total = guy.activity.moves_total;
    // meal is spent turn by turn: no debt, nothing leaves the larder before the end
    int turns = 0;
    int lowest = guy.get_moves();
    while( guy.activity.id() == ACT_CAMP_MEAL && turns < 600 ) {
        CHECK( own.food_supply().kcal() == 2000 );
        run_npc_turn( guy );
        lowest = std::min( lowest, guy.get_moves() );
        turns++;
    }
    REQUIRE( guy.activity.id() != ACT_CAMP_MEAL );
    CHECK( lowest > -guy.get_speed() );
    CHECK( guy.stomach.contains() > 0_ml );
    nutrients portion;
    portion.calories = ( 2000 - own.food_supply().kcal() ) * 1000;
    REQUIRE( portion.kcal() > 0 );
    CHECK( moves_total == to_moves<int>( guy.get_consume_time( camp.make_fake_food( portion ) ) ) );
    // meal's first turn is spent on the turn it starts
    CHECK( turns + 1 >= moves_total / guy.get_speed() );
}

TEST_CASE( "reserved_ground_food_is_not_a_source", "[npc][needs]" )
{
    npc &guy = spawn_supplied_follower( tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_stored_kcal( guy.get_healthy_kcal() / 2 );
    REQUIRE( guy.has_calorie_deficit() );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + tripoint::south;
    REQUIRE( here.i_at( adj ).empty() );
    item &sandwich = here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
    item_location loc( map_cursor( adj ), &sandwich );
    here.build_map_cache( 0 );
    REQUIRE_FALSE( guy.find_food_candidates().empty() );

    GIVEN( "a craft has reserved the sandwich" ) {
        craft_reservation_index::record rec;
        rec.craft_uid = 77000 + sandwich.uid().get_value();
        rec.provider_item_uids.push_back( sandwich.uid().get_value() );
        rec.expires_at = calendar::turn + 1_hours;
        get_craft_reservations().set( rec );
        REQUIRE( get_craft_reservations().is_reserved_uid( sandwich.uid().get_value() ) );
        on_out_of_scope release( []() {
            get_craft_reservations().clear();
        } );
        THEN( "neither offered nor eaten" ) {
            CHECK( guy.find_food_candidates().empty() );
            CHECK_FALSE( guy.may_take( loc ) );
            CHECK_FALSE( guy.consume_food_at( loc ) );
            CHECK( here.i_at( adj ).size() == 1 );
        }
        THEN( "a turn leaves it there" ) {
            run_npc_turn( guy );
            CHECK( here.i_at( adj ).size() == 1 );
            CHECK( guy.stomach.get_calories() == 0 );
        }
    }
}

TEST_CASE( "water_serving_policy_is_shared", "[npc][needs][water][camp]" )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    place_camp( mid, your_fac, 0 );
    npc &guy = spawn_camp_eater( mid );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_hunger( 0 );
    guy.set_thirst( 700 );
    map &here = get_map();
    const tripoint_bub_ms stream = mid + tripoint::south;
    here.ter_set( stream, ter_t_water_sh );
    item bottle( itype_bottle_plastic );
    REQUIRE( bottle.put_in( item( itype_water_clean, calendar::turn, 2 ),
                            pocket_type::CONTAINER ).success() );
    REQUIRE( guy.i_add( bottle ) );
    here.build_map_cache( 0 );
    const units::volume sip = guy.sip_of_water();
    const units::volume charge = item( itype_water_clean, calendar::turn, 1 ).volume();
    REQUIRE( sip < charge );
    // fill with solids until only room is left under the engorged line
    const auto fill_to_room = [&guy]( const units::volume & room ) {
        guy.stomach.empty();
        const units::volume line = guy.stomach.room_before_engorged( guy, guy.has_calorie_deficit() );
        REQUIRE( line > room );
        guy.stomach.ingest( { 0_ml, line - room, {} } );
        REQUIRE( guy.stomach.room_before_engorged( guy, guy.has_calorie_deficit() ) == room );
    };

    GIVEN( "room for a sip but not for a bottle's charge" ) {
        fill_to_room( 100_ml );
        THEN( "charge is refused whole, both sources serve the same sip" ) {
            CHECK_FALSE( guy.can_stomach( charge ) );
            CHECK( guy.can_stomach( sip ) );
            CHECK( guy.drinkable_part( sip ) == sip );
            CHECK_FALSE( guy.consume_food( npc::consume_filter::drink_only ) );
            REQUIRE( guy.drink_from_water_source( stream ) );
            CHECK( guy.stomach.get_water() == sip );
            REQUIRE( guy.consume_food_from_camp( npc::consume_filter::drink_only ) );
            CHECK( guy.stomach.get_water() == 2 * sip );
        }
    }
    GIVEN( "less room than a sip" ) {
        fill_to_room( sip / 2 );
        const units::volume room = guy.stomach.room_before_engorged( guy, guy.has_calorie_deficit() );
        THEN( "drink without a container is cut to the room" ) {
            CHECK( guy.drinkable_part( sip ) == room );
            REQUIRE( guy.drink_from_water_source( stream ) );
            CHECK( guy.stomach.get_water() == room );
            CHECK( guy.stomach.room_before_engorged( guy, guy.has_calorie_deficit() ) == 0_ml );
        }
    }
    GIVEN( "exactly at the line" ) {
        fill_to_room( 0_ml );
        THEN( "nothing drunk from anywhere, more of no use" ) {
            CHECK_FALSE( guy.can_stomach( 1_ml ) );
            CHECK( guy.drinkable_part( sip ) == 0_ml );
            CHECK_FALSE( guy.drink_from_water_source( stream ) );
            CHECK_FALSE( guy.consume_food_from_camp( npc::consume_filter::drink_only ) );
            CHECK_FALSE( guy.consume_food( npc::consume_filter::drink_only ) );
            CHECK_FALSE( guy.intake_useful( npc::need_goal_id::drink_water ) );
        }
    }
}

TEST_CASE( "npc_nonally_sleeps_when_tired", "[npc][needs]" )
{
    clear_map_without_vision();
    // 30+ minutes past turn_zero so can_sleep()'s 30-minute cooldown
    // (anchored to last_sleep_check default of turn_zero) does not
    // block the first evaluation.
    calendar::turn = calendar::turn_zero + 1_hours;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    REQUIRE_FALSE( guy.is_player_ally() );

    SECTION( "exhausted non-ally falls asleep when safe" ) {
        // Sleepiness 800 makes can_sleep() reliably pass despite bare-
        // ground comfort and rng(-8,8): sleepiness_factor ~26 dominates.
        guy.set_sleepiness( 800 );
        guy.set_mission( NPC_MISSION_SHELTER );
        guy.set_moves( 100 );

        guy.move();

        // NPCs call fall_asleep() directly on can_sleep() success.
        // Recovery only runs on the asleep branch in update_needs.
        CHECK( guy.has_effect( effect_sleep ) );
    }

    SECTION( "meth blocks non-ally sleep" ) {
        guy.set_sleepiness( 800 );
        guy.add_effect( effect_meth, 1_hours );
        guy.set_mission( NPC_MISSION_SHELTER );
        // idle instead of sleeping: keep it from walking up to talk
        guy.set_attitude( NPCATT_NULL );
        guy.set_moves( 100 );

        guy.move();

        // meth rules sleep out, so it doesn't lie down to try
        CHECK_FALSE( guy.has_effect( effect_sleep ) );
        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    }

    SECTION( "non-ally does not sleep in danger" ) {
        guy.set_sleepiness( 800 );
        // address_needs decides, execute_action performs. Together they
        // cover the decision gate and the sleep branch without needing
        // the full move() pipeline (which requires overmap/vision setup).
        // execute_action(npc_undecided) is safe -- just pauses.
        npc_action action = guy.address_needs( NPC_DANGER_VERY_LOW + 1 );
        guy.execute_action( action );

        CHECK_FALSE( guy.has_effect( effect_sleep ) );
        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    }

    SECTION( "below TIRED threshold does not trigger sleep" ) {
        guy.set_sleepiness( sleepiness_levels::TIRED / 2 );
        npc_action action = guy.address_needs( 0 );
        guy.execute_action( action );

        CHECK_FALSE( guy.has_effect( effect_sleep ) );
        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    }
}

// Thugs are guaranteed_hostile() by faction but start NPCATT_NULL.
// assess_danger() must detect faction hostility so combat beats sleep.

TEST_CASE( "faction_hostile_npc_detects_player_threat", "[npc][npc_ai]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    Character &player_character = get_player_character();
    npc &bandit = spawn_npc( player_character.pos_bub().xy() + point::south, "thug" );
    REQUIRE( rl_dist( player_character.pos_bub(), bandit.pos_bub() ) <= 1 );

    // Thug is guaranteed_hostile by faction, but attitude has not flipped yet.
    REQUIRE( bandit.guaranteed_hostile() );
    REQUIRE_FALSE( bandit.is_enemy() );

    bandit.regen_ai_cache();

    // assess_danger() must count the player as a threat even before the
    // attitude enum flips to NPCATT_KILL.
    CHECK( bandit.get_ai_danger() > 0 );
    CHECK( bandit.current_target() == static_cast<Creature *>( &player_character ) );
}

TEST_CASE( "follow close limits target selection only for player allies", "[npc][npc_ai]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    avatar &player = get_avatar();
    npc &guy = spawn_npc( player.pos_bub().xy() + point( 5, 0 ), "thug" );
    guy.set_mission( NPC_MISSION_NULL );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.rules.clear_flag( ally_rule::forbid_engage );
    REQUIRE_FALSE( guy.is_guarding() );

    SECTION( "hostile recognizes the player" ) {
        REQUIRE_FALSE( guy.is_player_ally() );
        REQUIRE( guy.sees( get_map(), player ) );
        player.set_wielded_item( item( itype_id( "battleaxe" ) ) );
        guy.personality.aggression = -20;
        const float threat = guy.evaluate_character( player, false, true );
        const int distance = rl_dist( guy.pos_bub(), player.pos_bub() );
        const int scaled_distance = std::max( 1, 100 * distance / player.get_speed() );
        REQUIRE( threat - 2.0f * ( scaled_distance - 1 ) > 1.0f );
        guy.regen_ai_cache();
        CHECK( guy.current_target() == static_cast<Creature *>( &player ) );
    }
    SECTION( "follower retains the spacing rule" ) {
        guy.set_attitude( NPCATT_FOLLOW );
        guy.set_fac( faction_your_followers );
        REQUIRE( guy.is_player_ally() );
        monster &threat = spawn_test_monster( "mon_zombie_hulk", guy.pos_bub() + point::east );
        REQUIRE( guy.sees( get_map(), threat ) );
        guy.regen_ai_cache();
        CHECK( guy.current_target() == nullptr );
        guy.rules.clear_flag( ally_rule::follow_close );
        guy.regen_ai_cache();
        CHECK( guy.current_target() == static_cast<Creature *>( &threat ) );
    }
}

TEST_CASE( "ecology_covert_scout_relationship_is_exact_and_actor_specific",
           "[npc][npc_ai][bandit][covert_disposition]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    Character &player_character = get_player_character();
    npc &scout = spawn_npc( player_character.pos_bub().xy() + point::south, "thug" );
    npc &partner = spawn_npc( player_character.pos_bub().xy() + point::east, "thug" );
    npc &bystander = spawn_npc( player_character.pos_bub().xy() + point::west, "thug" );
    npc &defender = spawn_npc( player_character.pos_bub().xy() + point::north, "test_talker" );
    defender.set_fac( faction_your_followers );
    REQUIRE( defender.is_player_ally() );
    REQUIRE( scout.get_attitude() == NPCATT_NULL );
    REQUIRE( partner.get_attitude() == NPCATT_NULL );
    REQUIRE( bystander.get_attitude() == NPCATT_NULL );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    live_state = bandit_live_world::world_state();

    bandit_live_world::site_record site;
    site.site_id = "covert-npc-test-site";
    site.living_total = 2;
    site.members.push_back( { scout.getID(), "thug", scout.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    site.members.push_back( { partner.getID(), "thug", partner.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    bandit_live_world::active_outing_state &outing = site.active_outing;
    outing.schema_version = 10;
    outing.kind = bandit_live_world::outing_kind::structural_sortie;
    outing.activity_id = "covert-npc-test-outing";
    outing.camp_id = site.site_id;
    outing.generation = 1;
    outing.member_ids = { scout.getID(), partner.getID() };
    outing.leader_id = scout.getID();
    const tripoint_abs_omt watch_omt = scout.pos_abs_omt();
    const tripoint_abs_omt approach_omt( watch_omt.x() - 1, watch_omt.y(), watch_omt.z() );
    outing.shared_route = { approach_omt, approach_omt, watch_omt,
                            approach_omt, approach_omt
                          };
    outing.waypoint_index = 2;
    outing.target_omt = tripoint_abs_omt( watch_omt.x() + 3, watch_omt.y(), watch_omt.z() );
    outing.phase = bandit_live_world::scout_phase::observing;
    outing.owner = bandit_live_world::simulation_owner::local;
    outing.handoff_epoch = 1;
    outing.started_minutes = 0;
    outing.local_contact_minutes = 1;
    outing.last_progress_minutes = 1;
    outing.last_advanced_minutes = 1;
    outing.target_footprint = { outing.target_omt };
    outing.selected_watch_kind = bandit_live_world::structural_watch_kind::exact;
    outing.selected_watch_omt = watch_omt;
    outing.selected_watch_route_cost = 1;
    outing.local_handoff.activity_id = outing.activity_id;
    outing.local_handoff.activity_generation = outing.generation;
    outing.local_handoff.handoff_epoch = outing.handoff_epoch;
    outing.local_handoff.waypoint_index = outing.waypoint_index;
    outing.local_handoff.phase = outing.phase;
    outing.local_handoff.route_position = watch_omt;
    outing.local_handoff.approach_from = approach_omt;
    outing.local_handoff.egress_omt = approach_omt;
    outing.local_handoff.cohesion_leader_id = scout.getID();
    outing.local_handoff.cohesion_assembled = true;
    outing.local_handoff.committed_minutes = 1;
    const tripoint_abs_ms watch_origin = project_to<coords::ms>( watch_omt );
    const tripoint_abs_ms scout_entry( watch_origin.x() + 8, watch_origin.y() + 8,
                                       watch_origin.z() );
    const tripoint_abs_ms partner_entry( watch_origin.x() + 9, watch_origin.y() + 8,
                                         watch_origin.z() );
    outing.local_handoff.members = {
        {
            scout.getID(), scout.pos_abs(), scout_entry,
            tripoint_abs_ms( scout_entry.x(), scout_entry.y() + 1, scout_entry.z() ),
            scout_entry, 100, false
        },
        {
            partner.getID(), partner.pos_abs(), partner_entry,
            tripoint_abs_ms( partner_entry.x(), partner_entry.y() + 1, partner_entry.z() ),
            partner_entry, 100, false
        }
    };
    outing.local_handoff.cohesion_best_staging_distances.assign(
        outing.local_handoff.members.size(), 0 );
    const tripoint_abs_omt target_camp_omt = outing.target_omt;
    live_state.sites.push_back( std::move( site ) );

    faction *scout_faction = scout.get_faction();
    REQUIRE( scout_faction != nullptr );
    const int previous_likes = scout_faction->likes_u;
    const int previous_respects = scout_faction->respects_u;
    const int previous_trusts = scout_faction->trusts_u;
    on_out_of_scope restore_faction( [scout_faction, previous_likes, previous_respects,
                   previous_trusts]() {
        scout_faction->likes_u = previous_likes;
        scout_faction->respects_u = previous_respects;
        scout_faction->trusts_u = previous_trusts;
    } );

    CHECK_FALSE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE_FALSE( overmap_buffer.has_camp( target_camp_omt ) );
    scout.on_attacked( player_character );
    CHECK( scout.get_attitude() == NPCATT_NULL );
    CHECK_FALSE( scout.hit_by_player );
    CHECK( scout_faction->likes_u == previous_likes );
    overmap_buffer.add_camp( basecamp( "covert target camp", target_camp_omt ) );
    REQUIRE( overmap_buffer.has_camp( target_camp_omt ) );
    on_out_of_scope remove_target_camp( [target_camp_omt]() {
        overmap_buffer.remove_camp( target_camp_omt.xy() );
    } );
    const std::optional<basecamp *> target_camp = overmap_buffer.find_camp(
                target_camp_omt.xy() );
    REQUIRE( target_camp );
    REQUIRE( *target_camp != nullptr );
    ( *target_camp )->set_owner( faction_id( "free_merchants" ) );
    CHECK_FALSE( ( *target_camp )->is_player_owned() );
    CHECK_FALSE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    ( *target_camp )->set_owner( faction_id::NULL_ID() );
    CHECK( ( *target_camp )->is_player_owned() );
    const tripoint_abs_omt nearby_foreign_camp_omt( target_camp_omt.x() - 2,
            target_camp_omt.y() - 2, target_camp_omt.z() );
    basecamp nearby_foreign_camp( "nearby foreign camp", nearby_foreign_camp_omt );
    nearby_foreign_camp.set_owner( faction_id( "free_merchants" ) );
    overmap_buffer.add_camp( nearby_foreign_camp );
    on_out_of_scope remove_nearby_foreign_camp( [nearby_foreign_camp_omt]() {
        overmap_buffer.remove_camp( nearby_foreign_camp_omt.xy() );
    } );
    CHECK( overmap_buffer.is_player_camp_omt( target_camp_omt ) );

    CHECK( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( partner.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK_FALSE( bystander.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK_FALSE( scout.guaranteed_hostile() );
    CHECK( scout.attitude_to( player_character ) == Creature::Attitude::NEUTRAL );
    CHECK( player_character.attitude_to( scout ) == Creature::Attitude::NEUTRAL );
    CHECK( scout.attitude_to( defender ) == Creature::Attitude::NEUTRAL );
    CHECK( defender.attitude_to( scout ) == Creature::Attitude::NEUTRAL );
    CHECK( scout.basic_symbol_color() == c_pink );
    CHECK( bystander.guaranteed_hostile() );

    scout.regen_ai_cache();
    CHECK( scout.current_target() != static_cast<Creature *>( &player_character ) );
    CHECK( scout.get_attitude() == NPCATT_NULL );
    CHECK( scout_faction->likes_u == previous_likes );

    // Harmful ranged acceptance invokes this persisted attack path before ballistics.
    scout.on_attacked( player_character );
    CHECK_FALSE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( scout.is_enemy() );
    CHECK( scout.guaranteed_hostile() );
    CHECK( player_character.attitude_to( scout ) == Creature::Attitude::HOSTILE );
    CHECK( scout.basic_symbol_color() == c_red );
    std::ostringstream saved_scout;
    JsonOut scout_out( saved_scout );
    scout.serialize( scout_out );
    JsonValue scout_in = json_loader::from_string( saved_scout.str() );
    npc loaded_scout;
    loaded_scout.deserialize( scout_in.get_object() );
    CHECK( loaded_scout.is_enemy() );
    CHECK( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    npc targeting_cpu;
    targeting_cpu.set_body();
    targeting_cpu.set_fake( true );
    targeting_cpu.set_fac( faction_id( "free_merchants" ) );
    targeting_cpu.setpos( here, player_character.pos_bub() + point( 8, 8 ) );
    arm_shooter( targeting_cpu, itype_M24 );
    targeting_cpu.recoil = MAX_RECOIL;
    REQUIRE_FALSE( targeting_cpu.is_player_ally() );
    partner.on_attacked( targeting_cpu );
    CHECK( partner.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( targeting_cpu.fire_gun( here, partner.pos_bub(), 1,
                                     *targeting_cpu.get_wielded_item(), item_location(),
                                     &player_character ) > 0 );
    CHECK( partner.is_enemy() );

    partner.set_attitude( NPCATT_NULL );
    partner.hit_by_player = false;
    CHECK( partner.has_ecology_covert_noncombat_relationship( player_character ) );
    partner.on_attacked( defender );
    CHECK_FALSE( partner.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( partner.hit_by_player );
    CHECK( partner.is_enemy() );
}

TEST_CASE( "ordinary_creature_visibility_excludes_debug_clairvoyance",
           "[npc][bandit][covert_burn]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    const tripoint_bub_ms target = player_character.pos_bub() + tripoint::east * 4;
    npc &scout = spawn_npc( target.xy(), "thug" );
    here.ter_set( player_character.pos_bub() + tripoint::east * 2, ter_t_wall );
    here.build_map_cache( player_character.posz(), true );
    player_character.set_mutation( trait_DEBUG_CLAIRVOYANCE );
    player_character.recalc_sight_limits();
    on_out_of_scope remove_clairvoyance( [&player_character]() {
        player_character.unset_mutation( trait_DEBUG_CLAIRVOYANCE );
        player_character.recalc_sight_limits();
    } );

    REQUIRE( player_character.sees( here, scout ) );
    CHECK_FALSE( player_character.sees_without_clairvoyance( here, scout ) );
}

static bandit_live_world::site_record make_live_covert_optics_site(
    npc &scout, npc &partner, const int current_minutes )
{
    const tripoint_abs_omt watch_omt = scout.pos_abs_omt();
    const tripoint_abs_omt approach_omt( watch_omt.x() - 1, watch_omt.y(), watch_omt.z() );
    const tripoint_abs_omt anchor_omt( watch_omt.x() - 2, watch_omt.y(), watch_omt.z() );
    const tripoint_abs_omt target_omt( watch_omt.x() + 3, watch_omt.y(), watch_omt.z() );

    bandit_live_world::site_record site;
    site.site_id = "allied-observer-optics-site";
    site.anchor = anchor_omt;
    site.footprint = { anchor_omt };
    site.living_total = 2;
    site.members.push_back( { scout.getID(), "thug", scout.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    site.members.push_back( { partner.getID(), "thug", partner.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    bandit_live_world::active_outing_state &outing = site.active_outing;
    outing.schema_version = 10;
    outing.kind = bandit_live_world::outing_kind::structural_sortie;
    outing.activity_id = "allied-observer-optics-outing";
    outing.camp_id = site.site_id;
    outing.generation = 1;
    outing.member_ids = { scout.getID(), partner.getID() };
    outing.leader_id = scout.getID();
    outing.shared_route = { anchor_omt, approach_omt, watch_omt, approach_omt, anchor_omt };
    outing.waypoint_index = 2;
    outing.target_id = "allied-observer-optics-target";
    outing.target_omt = target_omt;
    outing.target_lead_revision = 1;
    outing.job_type = "scout";
    outing.phase = bandit_live_world::scout_phase::observing;
    outing.owner = bandit_live_world::simulation_owner::local;
    outing.handoff_epoch = 1;
    outing.started_minutes = current_minutes - 2;
    outing.local_contact_minutes = current_minutes - 1;
    outing.last_progress_minutes = current_minutes - 1;
    outing.last_advanced_minutes = current_minutes - 1;
    outing.target_footprint = { target_omt };
    outing.selected_watch_kind = bandit_live_world::structural_watch_kind::exact;
    outing.selected_watch_omt = watch_omt;
    outing.selected_watch_route_cost = 2;
    outing.local_handoff.activity_id = outing.activity_id;
    outing.local_handoff.activity_generation = outing.generation;
    outing.local_handoff.handoff_epoch = outing.handoff_epoch;
    outing.local_handoff.waypoint_index = outing.waypoint_index;
    outing.local_handoff.phase = outing.phase;
    outing.local_handoff.route_position = watch_omt;
    outing.local_handoff.approach_from = approach_omt;
    outing.local_handoff.egress_omt = approach_omt;
    outing.local_handoff.cohesion_leader_id = scout.getID();
    outing.local_handoff.cohesion_assembled = true;
    outing.local_handoff.committed_minutes = current_minutes - 1;
    const tripoint_abs_ms watch_origin = project_to<coords::ms>( watch_omt );
    const tripoint_abs_ms scout_entry( watch_origin.x() + 8, watch_origin.y() + 8,
                                       watch_origin.z() );
    const tripoint_abs_ms partner_entry( watch_origin.x() + 10, watch_origin.y() + 8,
                                         watch_origin.z() );
    outing.local_handoff.members = {
        {
            scout.getID(), scout.pos_abs(), scout_entry,
            tripoint_abs_ms( scout_entry.x(), scout_entry.y() + 1, scout_entry.z() ),
            scout_entry, 100, false
        },
        {
            partner.getID(), partner.pos_abs(), partner_entry,
            tripoint_abs_ms( partner_entry.x(), partner_entry.y() + 1, partner_entry.z() ),
            partner_entry, 100, false
        }
    };
    outing.local_handoff.cohesion_best_staging_distances.assign(
        outing.local_handoff.members.size(), 0 );
    return site;
}

static std::string serialize_live_world_for_optics_test(
    const bandit_live_world::world_state &world )
{
    std::ostringstream out;
    JsonOut json( out );
    world.serialize( json );
    return out.str();
}

TEST_CASE( "live aftermath leaves structural outings to structural maintenance",
           "[npc][bandit][structural_ownership]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    const time_point original_time = calendar::turn;
    on_out_of_scope restore_time( [original_time]() {
        set_time( original_time );
    } );
    set_time_to_day();

    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const std::vector<character_id> generated_ids = { scout.getID(), partner.getID() };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::active_outing_state &structural =
        live_state.sites.front().active_outing;
    structural.started_minutes = -1;
    structural.expected_return_minutes = -1;
    structural.missing_deadline_minutes = -1;
    structural.last_progress_minutes = current_minutes - 1;
    structural.last_advanced_minutes = current_minutes - 1;
    const bandit_live_world::scout_phase structural_phase = structural.phase;
    const int structural_waypoint = structural.waypoint_index;
    const int structural_started = structural.started_minutes;
    const int structural_expected_return = structural.expected_return_minutes;
    const int structural_missing_deadline = structural.missing_deadline_minutes;
    const int structural_last_progress = structural.last_progress_minutes;
    const int structural_last_advanced = structural.last_advanced_minutes;

    CHECK_FALSE( process_live_bandit_aftermath_for_test() );
    CHECK( structural.phase == structural_phase );
    CHECK( structural.waypoint_index == structural_waypoint );
    CHECK( structural.started_minutes == structural_started );
    CHECK( structural.expected_return_minutes == structural_expected_return );
    CHECK( structural.missing_deadline_minutes == structural_missing_deadline );
    CHECK( structural.last_progress_minutes == structural_last_progress );
    CHECK( structural.last_advanced_minutes == structural_last_advanced );

    structural.kind = bandit_live_world::outing_kind::scout_sortie;
    structural.schema_version = 5;
    structural.phase = bandit_live_world::scout_phase::outbound;
    structural.owner = bandit_live_world::simulation_owner::abstract;
    structural.handoff_epoch = 0;
    structural.local_contact_minutes = -1;
    structural.last_progress_minutes = -1;
    structural.last_advanced_minutes = -1;
    structural.local_handoff = bandit_live_world::local_handoff_snapshot();
    structural.target_footprint.clear();
    structural.selected_watch_kind = bandit_live_world::structural_watch_kind::none;
    structural.selected_watch_omt = tripoint_abs_omt();
    structural.selected_watch_route_cost = -1;

    CHECK( process_live_bandit_aftermath_for_test() );
    CHECK( structural.started_minutes == current_minutes );
}

TEST_CASE( "loaded_structural_pair_leaves_home_routes_to_structural_maintenance",
           "[npc][bandit][structural_ownership]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    const time_point original_time = calendar::turn;
    on_out_of_scope restore_time( [original_time]() {
        set_time( original_time );
    } );
    set_time_to_day();

    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const std::vector<character_id> generated_ids = { scout.getID(), partner.getID() };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    site.active_outing.phase = bandit_live_world::scout_phase::returning_home;
    site.active_outing.local_handoff.phase = site.active_outing.phase;
    const tripoint_abs_omt target_omt = site.active_outing.target_omt;
    for( npc *member : {
             &scout, &partner
         } ) {
        member->goal = site.anchor;
        member->omt_path = { target_omt, site.anchor };
        member->set_mission( NPC_MISSION_TRAVELLING );
        REQUIRE( member->is_travelling() );
        REQUIRE( std::find( member->omt_path.begin(), member->omt_path.end(), target_omt ) !=
                 member->omt_path.end() );
    }

    process_live_bandit_aftermath_for_test();

    for( const npc *member : {
             &scout, &partner
         } ) {
        REQUIRE( member->is_travelling() );
        REQUIRE_FALSE( member->omt_path.empty() );
        CHECK( member->goal == site.anchor );
        CHECK( member->omt_path == std::vector<tripoint_abs_omt> { target_omt, site.anchor } );
    }
}

TEST_CASE( "inactive_structural_pair_physically_returns_through_report_and_decision",
           "[npc][bandit][physical_return_integration]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    const time_point original_time = calendar::turn;
    on_out_of_scope restore_time( [original_time]() {
        set_time( original_time );
    } );
    set_time_to_day();

    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    npc &camp_reserve = spawn_npc( point_bub_ms( 58, 52 ), "thug" );
    const std::vector<character_id> generated_ids = {
        scout.getID(), partner.getID(), camp_reserve.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    const tripoint_abs_omt player_omt = get_avatar().pos_abs_omt();
    const tripoint_abs_omt start_omt( player_omt.x() + 12, player_omt.y(), player_omt.z() );
    scout.spawn_at_omt( start_omt );
    partner.spawn_at_omt( start_omt );
    REQUIRE( scout.pos_abs_omt() == start_omt );
    REQUIRE( partner.pos_abs_omt() == start_omt );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    site.site_kind = bandit_live_world::owned_site_kind::bandit_camp;
    site.profile = bandit_live_world::hostile_site_profile::camp_style;
    site.routine_activated_minutes = current_minutes;
    camp_reserve.spawn_at_omt( site.anchor );
    site.living_total++;
    site.members.push_back( { camp_reserve.getID(), "thug", camp_reserve.pos_abs(),
                              bandit_live_world::member_state::at_home, false, "" } );
    const bandit_live_world::local_handoff_snapshot prepared_handoff =
        site.active_outing.local_handoff;
    site.active_outing.clear();
    for( bandit_live_world::member_record &member : site.members ) {
        member.state = bandit_live_world::member_state::at_home;
        member.wounded_or_unready = false;
    }
    const tripoint_abs_omt target_omt( site.anchor.x() + 5, site.anchor.y(), site.anchor.z() );
    const bandit_live_world::structural_bounty_read bounty =
        bandit_live_world::classify_structural_bounty_terrain( "house_base" );
    REQUIRE( bandit_live_world::upsert_structural_bounty_lead(
                 site, target_omt, bounty, current_minutes ) );
    const std::string lead_id = bandit_live_world::make_structural_bounty_lead_id(
                                    site.site_id, target_omt, "town" );
    const bandit_live_world::camp_map_lead *lead = site.intelligence_map.find_lead( lead_id );
    REQUIRE( lead != nullptr );
    const bandit_live_world::structural_outing_plan structural_plan =
        bandit_live_world::plan_structural_bounty_outing( site, *lead, current_minutes );
    REQUIRE( structural_plan.valid );
    REQUIRE( bandit_live_world::apply_structural_bounty_outing_plan(
                 site, structural_plan, current_minutes ) );
    bandit_live_world::active_outing_state &outing = site.active_outing;
    const std::vector<character_id> expected_pair = { scout.getID(), partner.getID() };
    REQUIRE( outing.member_ids == expected_pair );
    outing.phase = bandit_live_world::scout_phase::returning_home;
    outing.owner = bandit_live_world::simulation_owner::local;
    outing.handoff_epoch = 1;
    outing.waypoint_index = static_cast<int>( outing.shared_route.size() ) - 2;
    outing.local_handoff = prepared_handoff;
    outing.local_handoff.activity_id = outing.activity_id;
    outing.local_handoff.activity_generation = outing.generation;
    outing.local_handoff.handoff_epoch = outing.handoff_epoch;
    outing.local_handoff.waypoint_index = outing.waypoint_index;
    outing.local_handoff.phase = outing.phase;
    const tripoint_abs_omt &homeward_omt = outing.shared_route[
         static_cast<std::size_t>( outing.waypoint_index )];
    outing.local_handoff.route_position = homeward_omt;
    outing.local_handoff.approach_from = outing.shared_route[
         static_cast<std::size_t>( outing.waypoint_index - 1 )];
    outing.local_handoff.egress_omt = outing.shared_route.back();
    outing.local_handoff.committed_minutes = current_minutes;
    outing.local_handoff.cohesion_best_staging_distances.assign(
        outing.local_handoff.members.size(), 0 );
    outing.local_handoff.cohesion_assembled = true;
    outing.local_handoff.cohesion_deadline_minutes = -1;
    outing.local_handoff.cohesion_reroutes_used = 0;
    outing.local_handoff.cohesion_abort_return = false;
    const tripoint_abs_ms homeward_origin = project_to<coords::ms>( homeward_omt );
    for( std::size_t index = 0; index < outing.local_handoff.members.size(); ++index ) {
        bandit_live_world::local_handoff_member_snapshot &snapshot =
            outing.local_handoff.members[index];
        snapshot.entry_position = tripoint_abs_ms( homeward_origin.x() + static_cast<int>( index ),
                                  homeward_origin.y(), homeward_origin.z() );
        snapshot.staging_position = tripoint_abs_ms( homeward_origin.x() + static_cast<int>( index ),
                                    homeward_origin.y() + 4, homeward_origin.z() );
        snapshot.exit_position = snapshot.entry_position;
    }
    outing.assessment.observation_started_minutes = current_minutes - 60;
    outing.assessment.last_progress_minutes = current_minutes;
    outing.assessment.pinned_target_revision = outing.target_lead_revision;
    outing.assessment.exit_reason = "ordinary exposure ended the watch";
    for( const character_id member_id : outing.member_ids ) {
        bandit_live_world::member_record *member = site.find_member( member_id );
        REQUIRE( member != nullptr );
        member->state = bandit_live_world::member_state::outbound;
    }
    const tripoint_abs_omt camp_omt = site.anchor;
    const tripoint_abs_omt approach_omt( start_omt.x() - 1, start_omt.y(), start_omt.z() );
    REQUIRE( camp_omt == tripoint_abs_omt( start_omt.x() - 2, start_omt.y(), start_omt.z() ) );

    std::vector<std::pair<tripoint_abs_omt, oter_id>> previous_terrain;
    for( const tripoint_abs_omt &omt : {
             camp_omt, approach_omt, start_omt
         } ) {
        previous_terrain.emplace_back( omt, overmap_buffer.ter( omt ) );
        overmap_buffer.ter_set( omt, oter_id( "field" ) );
    }
    on_out_of_scope restore_terrain( [&previous_terrain]() {
        for( const std::pair<tripoint_abs_omt, oter_id> &entry : previous_terrain ) {
            overmap_buffer.ter_set( entry.first, entry.second );
        }
    } );

    for( npc *member : {
             &scout, &partner
         } ) {
        member->goal = camp_omt;
        member->omt_path = { camp_omt, approach_omt };
        member->set_mission( NPC_MISSION_TRAVELLING );
        REQUIRE( member->has_omt_destination() );
    }
    const std::string activity_id = outing.activity_id;
    const std::string site_id = site.site_id;
    const int generation = outing.generation;
    const std::vector<character_id> pair_ids = outing.member_ids;
    const std::vector<tripoint_abs_omt> initial_positions = {
        scout.pos_abs_omt(), partner.pos_abs_omt()
    };

    REQUIRE( bandit_live_world::current_external_simulation_cursor( site ) );

    g->reload_npcs();
    REQUIRE_FALSE( scout.is_active() );
    REQUIRE_FALSE( partner.is_active() );

    bool moved = false;
    bool dematerialized = false;
    for( int tick = 0; tick < 12; ++tick ) {
        bandit_live_world::site_record *current_site = live_state.find_site( site_id );
        REQUIRE( current_site != nullptr );
        if( !current_site->active_outing.is_active() ) {
            break;
        }
        set_time( calendar::turn + 1_hours );
        process_overmap_npc_move_for_test();
        current_site = live_state.find_site( site_id );
        REQUIRE( current_site != nullptr );
        const shared_ptr_fast<npc> persisted_scout = overmap_buffer.find_npc( pair_ids[0] );
        const shared_ptr_fast<npc> persisted_partner = overmap_buffer.find_npc( pair_ids[1] );
        REQUIRE( persisted_scout );
        REQUIRE( persisted_partner );
        moved = moved || persisted_scout->pos_abs_omt() != initial_positions[0] ||
                persisted_partner->pos_abs_omt() != initial_positions[1];
        dematerialized = dematerialized ||
                         ( current_site->active_outing.is_active() &&
                           current_site->active_outing.owner ==
                           bandit_live_world::simulation_owner::abstract );
    }

    const bandit_live_world::site_record *completed_site = live_state.find_site( site_id );
    REQUIRE( completed_site != nullptr );
    CHECK( moved );
    CHECK( dematerialized );
    CHECK( completed_site->applied_return_generation == generation );
    CHECK( completed_site->applied_report_generation == generation );
    for( const character_id member_id : pair_ids ) {
        const bandit_live_world::member_record *member = completed_site->find_member( member_id );
        REQUIRE( member != nullptr );
        CHECK( member->state == bandit_live_world::member_state::at_home );
    }
    CHECK_FALSE( completed_site->active_outing.is_active() );
    REQUIRE( completed_site->current_scout_report.is_present() );
    CHECK( completed_site->current_scout_report.source_activity_id == activity_id );
    CHECK( completed_site->current_scout_report.source_generation == generation );
    CHECK( completed_site->current_scout_report.assessment.exit_reason ==
           "ordinary exposure ended the watch" );
    CHECK( completed_site->camp_decision.state ==
           bandit_live_world::camp_decision_state::report_awaiting_assessment );
    CHECK( completed_site->camp_decision.source_report_activity_id == activity_id );
    CHECK( completed_site->camp_decision.source_report_generation == generation );
}

TEST_CASE( "structural_casualty_survivor_reaches_physical_return_receipt",
           "[npc][bandit][physical_return_integration][r004]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    const time_point original_time = calendar::turn;
    on_out_of_scope restore_time( [original_time]() {
        set_time( original_time );
    } );
    set_time_to_day();

    npc &fallen = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &survivor = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const character_id fallen_id = fallen.getID();
    const character_id survivor_id = survivor.getID();
    const std::vector<character_id> generated_ids = { fallen.getID(), survivor.getID() };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );
    const int current_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site( fallen, survivor, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    const std::string site_id = site.site_id;
    site.anchor = tripoint_abs_omt( site.anchor.x() - 2, site.anchor.y(), site.anchor.z() );
    site.footprint = { site.anchor };
    site.site_kind = bandit_live_world::owned_site_kind::bandit_camp;
    site.profile = bandit_live_world::hostile_site_profile::camp_style;
    site.routine_activated_minutes = current_minutes;
    site.active_outing.clear();
    for( bandit_live_world::member_record &member : site.members ) {
        member.state = bandit_live_world::member_state::at_home;
        member.wounded_or_unready = false;
    }
    const tripoint_abs_omt target_omt( site.anchor.x() + 5, site.anchor.y(), site.anchor.z() );
    const bandit_live_world::structural_bounty_read bounty =
        bandit_live_world::classify_structural_bounty_terrain( "house_base" );
    REQUIRE( bandit_live_world::upsert_structural_bounty_lead(
                 site, target_omt, bounty, current_minutes ) );
    const std::string lead_id = bandit_live_world::make_structural_bounty_lead_id(
                                    site.site_id, target_omt, "town" );
    const bandit_live_world::camp_map_lead *lead = site.intelligence_map.find_lead( lead_id );
    REQUIRE( lead != nullptr );
    const bandit_live_world::structural_outing_plan plan =
        bandit_live_world::plan_structural_bounty_outing( site, *lead, current_minutes );
    REQUIRE( plan.valid );
    REQUIRE( bandit_live_world::apply_structural_bounty_outing_plan( site, plan, current_minutes ) );
    bandit_live_world::active_outing_state &outing = site.active_outing;
    const std::optional<bandit_live_world::simulation_advance_cursor> handoff_cursor =
        bandit_live_world::current_external_simulation_cursor( site );
    REQUIRE( handoff_cursor );
    const tripoint_abs_omt initial_omt = outing.shared_route.front();
    const tripoint_abs_ms initial_origin = project_to<coords::ms>( initial_omt );
    std::vector<bandit_live_world::local_handoff_member_read> handoff_reads;
    for( std::size_t index = 0; index < outing.member_ids.size(); ++index ) {
        handoff_reads.push_back( { outing.member_ids[index], true, false, 90,
                                   index == 0 ? fallen.pos_abs() : survivor.pos_abs(),
                                   tripoint_abs_ms( initial_origin.x() + static_cast<int>( index ),
                                           initial_origin.y(), initial_origin.z() ),
                                   tripoint_abs_ms( initial_origin.x() + static_cast<int>( index ),
                                           initial_origin.y() + 1, initial_origin.z() ) } );
    }
    const bandit_live_world::local_handoff_plan handoff =
        bandit_live_world::plan_local_pair_handoff( site, *handoff_cursor, current_minutes,
                handoff_reads );
    REQUIRE( handoff.valid );
    REQUIRE( bandit_live_world::commit_local_pair_handoff( site, handoff,
    []( const bandit_live_world::local_handoff_member_snapshot & ) {
        return true;
    }, []( const bandit_live_world::local_handoff_member_snapshot & ) {} ) ==
    bandit_live_world::local_handoff_commit_result::applied );
    outing.phase = bandit_live_world::scout_phase::returning_home;
    outing.waypoint_index = 3;
    outing.local_handoff.phase = outing.phase;
    outing.local_handoff.waypoint_index = outing.waypoint_index;
    outing.local_handoff.route_position = outing.shared_route[3];
    outing.local_handoff.approach_from = outing.shared_route[2];
    outing.local_handoff.egress_omt = outing.shared_route.back();
    outing.local_handoff.committed_minutes = current_minutes;
    outing.local_handoff.cohesion_best_staging_distances.assign(
        outing.local_handoff.members.size(), 0 );
    const tripoint_abs_ms homeward_origin = project_to<coords::ms>
                                            ( outing.local_handoff.route_position );
    for( std::size_t index = 0; index < outing.local_handoff.members.size(); ++index ) {
        bandit_live_world::local_handoff_member_snapshot &snapshot =
            outing.local_handoff.members[index];
        snapshot.entry_position = tripoint_abs_ms( homeward_origin.x() + static_cast<int>( index ),
                                  homeward_origin.y(), homeward_origin.z() );
        snapshot.staging_position = tripoint_abs_ms( homeward_origin.x() + static_cast<int>( index ),
                                    homeward_origin.y() + 1, homeward_origin.z() );
        snapshot.exit_position = snapshot.entry_position;
    }
    outing.last_progress_minutes = current_minutes;
    outing.last_advanced_minutes = current_minutes;
    outing.assessment.observation_started_minutes = current_minutes - 60;
    outing.assessment.last_progress_minutes = current_minutes;
    outing.assessment.pinned_target_revision = outing.target_lead_revision;
    outing.assessment.exit_reason = "physical casualty return";
    outing.schema_version = 10;
    const tripoint_abs_omt &homeward_omt = outing.shared_route[
         static_cast<std::size_t>( outing.waypoint_index )];
    const int homeward_distance = std::max( { 1, std::abs( site.anchor.x() - homeward_omt.x() ),
                                            std::abs( site.anchor.y() - homeward_omt.y() ) } );
    outing.expected_return_minutes = current_minutes + std::clamp( homeward_distance * 10, 30, 180 );
    outing.missing_deadline_minutes = outing.expected_return_minutes + 24 * 60;
    const std::optional<bandit_live_world::simulation_advance_cursor> cursor =
        bandit_live_world::current_external_simulation_cursor( site );
    REQUIRE( cursor );
    REQUIRE( bandit_live_world::reconcile_local_pair_casualties(
    site, *cursor, { {
            fallen.getID(), bandit_live_world::member_state::dead,
            outing.local_handoff.members.front().exit_position
        }
    },
    current_minutes ) );
    g->reload_npcs();
    npc *const loaded_survivor = g->find_npc( survivor_id );
    REQUIRE( loaded_survivor != nullptr );
    map &here = get_map();
    CHECK_FALSE( here.inbounds( project_to<coords::ms>( site.anchor ) + point( SEEX, SEEY ) ) );
    const tripoint_abs_ms boundary_departure( 0, 47, loaded_survivor->pos_abs().z() );
    REQUIRE( here.inbounds( boundary_departure ) );
    loaded_survivor->setpos( here, here.get_bub( boundary_departure ) );
    loaded_survivor->goal = site.anchor;
    loaded_survivor->omt_path = { site.anchor,
                                  tripoint_abs_omt( -1, site.anchor.y(), site.anchor.z() ),
                                  tripoint_abs_omt( 0, site.anchor.y(), site.anchor.z() ),
                                  outing.shared_route[3]
                                };
    loaded_survivor->set_mission( NPC_MISSION_TRAVELLING );
    loaded_survivor->add_effect( effect_npc_suspend, 1_hours );
    const auto boundary_steps = live_bandit_homeward_boundary_steps_for_test();
    const auto boundary_step = boundary_steps.find( survivor_id );
    REQUIRE( boundary_step != boundary_steps.end() );
    CHECK( boundary_step->second.first == boundary_departure );
    CHECK_FALSE( here.inbounds( boundary_step->second.second ) );
    set_time( calendar::turn + 1_hours );
    process_overmap_npc_move_for_test();
    const bandit_live_world::site_record *site_after_overmap = live_state.find_site( site_id );
    REQUIRE( site_after_overmap != nullptr );
    REQUIRE( site_after_overmap->active_outing.member_return_receipts.size() == 1 );
    process_monsters_and_npcs_turn_for_test();
    const bandit_live_world::site_record *site_after_monmove = live_state.find_site( site_id );
    REQUIRE( site_after_monmove != nullptr );
    REQUIRE( site_after_monmove->active_outing.member_return_receipts.size() == 1 );
    CHECK( site_after_monmove->active_outing.member_return_receipts.front().member_id == survivor_id );
    CHECK( site_after_monmove->find_member( fallen_id )->state ==
           bandit_live_world::member_state::dead );
    CHECK( site_after_monmove->find_member( survivor_id )->state ==
           bandit_live_world::member_state::at_home );
    const bandit_live_world::structural_outing_result maintenance =
        bandit_live_world::advance_structural_bounty_outings(
            live_state, to_minutes<int>( calendar::turn - calendar::start_of_cataclysm ), {} );
    INFO( "maintenance notes=" << maintenance.notes.size() );
    const bandit_live_world::site_record *completed_site = live_state.find_site( site_id );
    REQUIRE( completed_site != nullptr );
    REQUIRE( completed_site->current_scout_report.is_present() );
    CHECK( completed_site->current_scout_report.provisional );
    CHECK( completed_site->current_scout_report.carrier_ids ==
           std::vector<character_id> { survivor_id } );
}

TEST_CASE( "loaded_visible_defender_adapter_keeps_exact_count_beyond_id_sample",
           "[npc][bandit][covert][visible_defender_power][defender_count]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    npc &initial_scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &initial_partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const character_id scout_id = initial_scout.getID();
    const character_id partner_id = initial_partner.getID();
    const tripoint_abs_omt watch_omt = initial_scout.pos_abs_omt();
    const tripoint_abs_ms watch_origin = project_to<coords::ms>( watch_omt );
    const tripoint_abs_ms scout_abs( watch_origin.x() + 2 * SEEX - 2,
                                     watch_origin.y() + SEEY, watch_origin.z() );
    initial_scout.setpos( here, here.get_bub( scout_abs ) );
    initial_partner.setpos( here, here.get_bub( tripoint_abs_ms(
                                scout_abs.x(), scout_abs.y() + 1, scout_abs.z() ) ) );
    REQUIRE( initial_scout.pos_abs_omt() == watch_omt );
    REQUIRE( initial_partner.pos_abs_omt() == watch_omt );

    const tripoint_abs_omt target_omt( watch_omt.x() + 3, watch_omt.y(), watch_omt.z() );
    const tripoint_abs_ms target_origin = project_to<coords::ms>( target_omt );
    const tripoint_bub_ms avatar_target_position = here.get_bub( tripoint_abs_ms(
                target_origin.x() + 5, scout_abs.y(), target_origin.z() ) );
    REQUIRE( here.inbounds( avatar_target_position ) );
    player_character.setpos( here, avatar_target_position );
    REQUIRE_FALSE( player_character.is_dead_state() );
    REQUIRE( player_character.pos_abs_omt() == target_omt );

    std::vector<character_id> generated_ids = { scout_id, partner_id };
    on_out_of_scope remove_generated_npcs( [&generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );
    std::vector<character_id> defender_ids;
    for( int index = 0; index < 16; ++index ) {
        const tripoint_bub_ms requested_position = here.get_bub( tripoint_abs_ms(
                    target_origin.x() + index % 4,
                    scout_abs.y() + 1 + index / 4, target_origin.z() ) );
        REQUIRE( here.inbounds( requested_position ) );
        npc &defender = spawn_npc( requested_position.xy(), "test_talker" );
        defender.set_fac( faction_your_followers );
        REQUIRE( defender.is_player_ally() );
        REQUIRE_FALSE( defender.is_dead() );
        REQUIRE( defender.is_active() );
        REQUIRE( defender.pos_abs_omt() == target_omt );
        defender_ids.push_back( defender.getID() );
        generated_ids.push_back( defender.getID() );
    }

    npc *scout = g->find_npc( scout_id );
    npc *partner = g->find_npc( partner_id );
    REQUIRE( scout != nullptr );
    REQUIRE( partner != nullptr );
    for( npc *observer : {
             scout, partner
         } ) {
        observer->set_fac( faction_id( "hells_raiders" ) );
        observer->set_attitude( NPCATT_NULL );
        observer->hit_by_player = false;
        REQUIRE( observer->is_active() );
        REQUIRE( observer->pos_abs_omt() == watch_omt );
        REQUIRE( observer->clairvoyance() == 0 );
    }

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    *scout, *partner, current_minutes ) );
    REQUIRE( bandit_live_world::current_external_simulation_cursor(
                 live_state.sites.front() ) );
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "defender count target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout->has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner->has_ecology_covert_noncombat_relationship( player_character ) );

    std::vector<const Character *> real_defenders = { &player_character };
    std::vector<std::string> real_stable_ids = { "avatar" };
    for( const character_id defender_id : defender_ids ) {
        const npc *defender = g->find_npc( defender_id );
        REQUIRE( defender != nullptr );
        REQUIRE( defender->is_player_ally() );
        REQUIRE_FALSE( defender->is_dead_state() );
        REQUIRE( defender->is_active() );
        REQUIRE( defender->pos_abs_omt() == target_omt );
        REQUIRE( scout->sees_without_clairvoyance( here, *defender ) );
        real_defenders.push_back( defender );
        real_stable_ids.push_back( "npc:" +
                                   std::to_string( defender_id.get_value() ) );
    }
    REQUIRE( scout->sees_without_clairvoyance( here, player_character ) );
    REQUIRE( real_defenders.size() == 17 );
    std::sort( real_stable_ids.begin(), real_stable_ids.end() );
    REQUIRE( std::adjacent_find( real_stable_ids.begin(), real_stable_ids.end() ) ==
             real_stable_ids.end() );

    const bool scout_has_gun = scout->get_wielded_item() &&
                               scout->get_wielded_item()->is_gun();
    int expected_power = 0;
    for( const Character *defender : real_defenders ) {
        const float deterministic_threat =
            scout->evaluate_character_threat_without_perception_fuzz(
                *defender, scout_has_gun, true );
        const int normalized_power = std::clamp( static_cast<int>( std::ceil(
                                         std::max( 0.0f, deterministic_threat ) /
                                         NPC_DANGER_VERY_LOW ) ), 1, 10 );
        expected_power = std::min( 200, expected_power + normalized_power );
    }
    REQUIRE( expected_power < 200 );

    scout_observation::site_reader watch_reader;
    std::string scout_watch_reason;
    std::string partner_watch_reason;
    const bool scout_watching = watch_reader.watching_member( live_state.sites.front(), *scout,
                                &scout_watch_reason );
    const bool partner_watching = watch_reader.watching_member( live_state.sites.front(), *partner,
                                  &partner_watch_reason );
    CAPTURE( scout_watching, scout_watch_reason, partner_watching, partner_watch_reason );
    REQUIRE( scout_watching );
    REQUIRE( partner_watching );
    // This controlled local handoff must have the same physical owner leases
    // as a real transfer before the live progress owner can commit.
    REQUIRE_FALSE( scout->get_bandit_live_world_projection_lease().present );
    REQUIRE_FALSE( partner->get_bandit_live_world_projection_lease().present );
    CHECK( bandit_live_world::record_live_covert_visible_defenders() == 0 );
    const auto &fixture_outing = live_state.sites.front().active_outing;
    const bandit_live_world_projection_lease lease{ true, live_state.sites.front().site_id,
            fixture_outing.activity_id, "local", fixture_outing.generation,
            fixture_outing.handoff_epoch, fixture_outing.last_advanced_minutes };
    sync_bandit_live_world_projection_lease_copies( *scout, lease );
    sync_bandit_live_world_projection_lease_copies( *partner, lease );
    REQUIRE( bandit_live_world::record_live_covert_visible_defenders() == 1 );
    const bandit_live_world::active_outing_state &outing =
        live_state.sites.front().active_outing;
    const auto observation = std::find_if(
                                 outing.observations.begin(), outing.observations.end(),
    []( const bandit_live_world::sortie_observation & candidate ) {
        return candidate.fact_key.rfind( "visible-defenders:", 0 ) == 0;
    } );
    REQUIRE( observation != outing.observations.end() );
    CHECK( observation->observed_defender_count == 17 );
    REQUIRE( observation->defender_ids.size() == 16 );
    CHECK( std::is_sorted( observation->defender_ids.begin(),
                           observation->defender_ids.end() ) );
    CHECK( std::adjacent_find( observation->defender_ids.begin(),
                               observation->defender_ids.end() ) ==
           observation->defender_ids.end() );
    const std::vector<std::string> expected_sample( real_stable_ids.begin(),
            real_stable_ids.begin() + 16 );
    CHECK( observation->defender_ids == expected_sample );
    CHECK( observation->observed_power_low == expected_power );
    CHECK( observation->observed_power_high == expected_power );
    CHECK( observation->share_state ==
           bandit_live_world::sortie_observation_share_state::observer_private );

    std::ostringstream saved_observation_out;
    JsonOut saved_observation_json( saved_observation_out );
    observation->serialize( saved_observation_json );
    const std::string saved_observation = saved_observation_out.str();
    JsonValue loaded_observation_json = json_loader::from_string( saved_observation );
    bandit_live_world::sortie_observation loaded_observation;
    loaded_observation.deserialize( loaded_observation_json.get_object() );
    CHECK( loaded_observation.observed_defender_count == 17 );
    CHECK( loaded_observation.defender_ids == expected_sample );
    CHECK( loaded_observation.observed_power_low == expected_power );
    CHECK( loaded_observation.share_state ==
           bandit_live_world::sortie_observation_share_state::observer_private );

    // Reduce the scene to the same one physical defender for both later
    // observations. Change the actor's actual health, never the receipt.
    for( const character_id id : defender_ids ) {
        g->remove_npc( id );
        overmap_buffer.remove_npc( id );
    }
    generated_ids = { scout_id, partner_id };
    on_out_of_scope reset_test_avatar( []() { clear_avatar(); } );
    player_character.set_all_parts_hp_to_max();
    player_character.set_wielded_item( item( itype_bat ) );
    // A cautious observer avoids both readings saturating at the minimum
    // normalized bucket, while the native evaluator owns both measurements.
    scout->personality.aggression = -10;
    const int healthy = bandit_live_world::normalize_hostile_camp_character_power(
                            scout->evaluate_character_threat_without_perception_fuzz(
                                player_character, scout_has_gun, true ) );
    REQUIRE( healthy > 1 );
    set_time( calendar::start_of_cataclysm + time_duration::from_minutes( current_minutes + 31 ) );
    REQUIRE( bandit_live_world::record_live_covert_visible_defenders() == 1 );
    const auto find_avatar_observation = [&]( const int at ) {
        const auto &records = live_state.sites.front().active_outing.observations;
        return std::find_if( records.begin(), records.end(), [&]( const auto &record ) {
            return record.observer_id == scout_id && record.observed_minutes == at &&
                   record.defender_ids == std::vector<std::string> { "avatar" };
        } );
    };
    const auto &healthy_records = live_state.sites.front().active_outing.observations;
    auto healthy_it = find_avatar_observation( current_minutes + 31 );
    REQUIRE( healthy_it != healthy_records.end() );
    const auto healthy_sighting = *healthy_it;
    CHECK( healthy_sighting.observed_power_low == healthy );
    CHECK( healthy_sighting.observed_power_high == healthy );
    player_character.set_all_parts_hp_cur( 1 );
    REQUIRE_FALSE( player_character.is_dead_state() );
    const int injured = bandit_live_world::normalize_hostile_camp_character_power(
                            scout->evaluate_character_threat_without_perception_fuzz(
                                player_character, scout_has_gun, true ) );
    REQUIRE( injured < healthy );
    set_time( calendar::start_of_cataclysm + time_duration::from_minutes( current_minutes + 62 ) );
    REQUIRE( bandit_live_world::record_live_covert_visible_defenders() == 1 );
    const auto &injured_records = live_state.sites.front().active_outing.observations;
    const auto injured_it = find_avatar_observation( current_minutes + 62 );
    REQUIRE( injured_it != injured_records.end() );
    CHECK( injured_it->defender_ids == healthy_sighting.defender_ids );
    CHECK( injured_it->defender_positions == healthy_sighting.defender_positions );
    CHECK( injured_it->observed_power_low == injured );
    CHECK( injured_it->observed_power_high < healthy_sighting.observed_power_low );
    CHECK( injured_it->equipment_detail == healthy_sighting.equipment_detail );
}

TEST_CASE( "live_response_selection_reads_loaded_and_unloaded_home_npc_owners",
           "[npc][bandit][response_selection]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    std::vector<character_id> generated_ids;
    std::vector<npc *> generated_npcs;
    for( int index = 0; index < 5; ++index ) {
        npc &member = spawn_npc( point_bub_ms( 48 + index, 52 ), "thug" );
        generated_ids.push_back( member.getID() );
        generated_npcs.push_back( &member );
    }
    on_out_of_scope remove_generated_npcs( [&generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    bandit_live_world::world_state world;
    bandit_live_world::site_record site;
    site.site_id = "live-response-selection-site";
    site.anchor = generated_npcs.front()->pos_abs_omt();
    site.footprint = { site.anchor };
    site.living_total = 5;
    for( npc *member : generated_npcs ) {
        REQUIRE( member->is_active() );
        REQUIRE( member->pos_abs_omt() == site.anchor );
        site.members.push_back( { member->getID(), "thug", member->pos_abs(),
                                  bandit_live_world::member_state::at_home, false, "" } );
    }
    world.sites.push_back( site );
    bandit_live_world::site_record &owned_site = world.sites.front();
    const std::string before = serialize_live_world_for_optics_test( world );

    const std::vector<bandit_live_world::response_member_power_read> loaded_reads =
        bandit_live_world::live_response_member_power_reads( owned_site );
    REQUIRE( loaded_reads.size() == 5 );
    for( const bandit_live_world::response_member_power_read &read : loaded_reads ) {
        CHECK( read.authoritative_present );
        CHECK( read.at_source_camp );
        CHECK( read.ready );
        CHECK( read.normalized_power >= 1 );
        CHECK( read.normalized_power <= 10 );
    }
    const bandit_live_world::response_party_selection_result loaded_selection =
        bandit_live_world::select_live_capable_response_party(
            owned_site, bandit_live_world::camp_report_policy::bandit_shakedown, 0 );
    REQUIRE( loaded_selection.eligible );
    CHECK( loaded_selection.party_size == 2 );
    CHECK( loaded_selection.required_local_reserve == 2 );
    CHECK( loaded_selection.reserve_member_ids.size() == 2 );
    CHECK( serialize_live_world_for_optics_test( world ) == before );

    for( const character_id id : generated_ids ) {
        g->remove_npc( id );
    }
    for( npc *member : generated_npcs ) {
        REQUIRE_FALSE( member->is_active() );
    }
    const std::vector<bandit_live_world::response_member_power_read> unloaded_reads =
        bandit_live_world::live_response_member_power_reads( owned_site );
    const bandit_live_world::response_party_selection_result unloaded_selection =
        bandit_live_world::select_live_capable_response_party(
            owned_site, bandit_live_world::camp_report_policy::bandit_shakedown, 0 );
    REQUIRE( unloaded_selection.eligible );
    CHECK( unloaded_reads.size() == loaded_reads.size() );
    CHECK( unloaded_selection.member_ids == loaded_selection.member_ids );
    CHECK( unloaded_selection.reserve_member_ids == loaded_selection.reserve_member_ids );
    CHECK( unloaded_selection.party_power == loaded_selection.party_power );
    CHECK( serialize_live_world_for_optics_test( world ) == before );

    g->load_npcs();
    npc *outside_member = g->find_npc( generated_ids.back() );
    REQUIRE( outside_member != nullptr );
    outside_member->setpos( here, outside_member->pos_bub( here ) + tripoint::east * ( 2 * SEEX ) );
    REQUIRE( outside_member->pos_abs_omt() != owned_site.anchor );
    const std::vector<bandit_live_world::response_member_power_read> outside_reads =
        bandit_live_world::live_response_member_power_reads( owned_site );
    const auto outside_read = std::find_if( outside_reads.begin(), outside_reads.end(),
    [outside_member]( const bandit_live_world::response_member_power_read & read ) {
        return read.npc_id == outside_member->getID();
    } );
    REQUIRE( outside_read != outside_reads.end() );
    CHECK_FALSE( outside_read->authoritative_present );
    CHECK_FALSE( outside_read->at_source_camp );
    const bandit_live_world::response_party_selection_result outside_selection =
        bandit_live_world::select_live_capable_response_party(
            owned_site, bandit_live_world::camp_report_policy::bandit_shakedown, 0 );
    REQUIRE( outside_selection.eligible );
    CHECK( std::find( outside_selection.member_ids.begin(), outside_selection.member_ids.end(),
                      outside_member->getID() ) == outside_selection.member_ids.end() );
    CHECK( std::find( outside_selection.reserve_member_ids.begin(),
                      outside_selection.reserve_member_ids.end(), outside_member->getID() ) ==
           outside_selection.reserve_member_ids.end() );

    npc *sleeping_member = g->find_npc( generated_ids.front() );
    REQUIRE( sleeping_member != nullptr );
    sleeping_member->add_effect( effect_sleep, 1_hours );
    const auto fallback = bandit_live_world::select_live_capable_response_party(
                              owned_site, bandit_live_world::camp_report_policy::bandit_shakedown, 0 );
    REQUIRE( fallback.eligible );
    CHECK( fallback.required_local_reserve == 0 );
    CHECK( fallback.member_ids.size() == 2 );
    for( const auto id : { outside_member->getID(), sleeping_member->getID() } ) {
        CHECK( std::find( fallback.member_ids.begin(), fallback.member_ids.end(), id ) ==
               fallback.member_ids.end() );
    }
    // This is a capability view for report-authorized response, not ordinary
    // peaceful robbery admission. No current report authorizes this site.
    CHECK_FALSE( bandit_live_world::plan_hostile_operation( owned_site,
                 bandit_live_world::hostile_operation_kind::shakedown,
    { owned_site.anchor, owned_site.anchor + point( 1, 0 ), owned_site.anchor + point( 3, 0 ) },
    owned_site.anchor + point( 1, 0 ), 0 ).valid );
    for( int i : { 1, 2 } ) {
        generated_npcs[i]->add_effect( effect_sleep, 1_hours );
    }
    CHECK_FALSE( bandit_live_world::select_live_capable_response_party(
                     owned_site, bandit_live_world::camp_report_policy::bandit_shakedown, 0 ).eligible );
    CHECK( serialize_live_world_for_optics_test( world ) == before );
}

TEST_CASE( "live_covert_burn_requires_an_eligible_allied_observer",
           "[npc][bandit][covert_burn][live_egress][visible_defender_power]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    npc &defender = spawn_npc( point_bub_ms( 54, 50 ), "test_talker" );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    defender.set_fac( faction_your_followers );
    REQUIRE( defender.is_player_ally() );
    REQUIRE( defender.is_active() );

    const std::vector<character_id> generated_ids = {
        defender.getID(), scout.getID(), partner.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    const std::vector<tripoint_bub_ms> avatar_cover = {
        tripoint_bub_ms( 52, 49, 0 ), tripoint_bub_ms( 52, 50, 0 ),
        tripoint_bub_ms( 52, 51, 0 )
    };
    std::vector<tripoint_bub_ms> defender_cover;
    for( int x = 55; x <= 57; ++x ) {
        for( int y = 49; y <= 51; ++y ) {
            defender_cover.emplace_back( x, y, 0 );
        }
    }
    std::vector<std::pair<tripoint_bub_ms, ter_id>> original_terrain;
    for( const tripoint_bub_ms &position : avatar_cover ) {
        original_terrain.emplace_back( position, here.ter( position ) );
        here.ter_set( position, ter_t_wall );
    }
    for( const tripoint_bub_ms &position : defender_cover ) {
        original_terrain.emplace_back( position, here.ter( position ) );
    }
    here.invalidate_map_cache( player_character.posz() );
    here.build_map_cache( player_character.posz(), true );
    on_out_of_scope restore_terrain( [&here, &original_terrain]() {
        for( const auto &entry : original_terrain ) {
            here.ter_set( entry.first, entry.second );
        }
        here.invalidate_map_cache( get_avatar().posz() );
        here.build_map_cache( get_avatar().posz(), true );
    } );

    for( const npc *member : {
             &scout, &partner
         } ) {
        REQUIRE_FALSE( player_character.sees_without_clairvoyance( here, *member ) );
        REQUIRE_FALSE( member->sees_without_clairvoyance( here, player_character ) );
    }
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    REQUIRE( bandit_live_world::current_external_simulation_cursor(
                 live_state.sites.front() ) );
    const tripoint_abs_omt target_omt = live_state.sites.front().active_outing.target_omt;
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "allied observer optics camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    const bandit_live_world::world_state pristine_world = live_state;
    const auto reset_owner_and_routes = [&]() {
        live_state = pristine_world;
        for( npc *member : {
                 &scout, &partner
             } ) {
            member->goto_to_this_pos = std::nullopt;
            member->clear_ai_guard_pos();
            member->path.clear();
            member->goal = npc::no_goal_point;
            member->omt_path.clear();
            member->set_mission( NPC_MISSION_GUARD );
        }
    };
    reset_owner_and_routes();

    const efftype_id effect_blind_local( "blind" );
    const tripoint_bub_ms avatar_origin = player_character.pos_bub( here );
    defender.add_effect( effect_sleep, 1_hours );
    defender.recalc_sight_limits();
    player_character.setpos( here, tripoint_bub_ms( 57, 50, 0 ) );
    player_character.add_effect( effect_sleep, 1_hours );
    player_character.recalc_sight_limits();
    reset_owner_and_routes();
    REQUIRE( player_character.in_sleep_state() );
    REQUIRE( player_character.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, player_character ) );
    std::string owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );

    player_character.remove_effect( effect_sleep );
    player_character.add_effect( effect_blind_local, 1_hours );
    player_character.recalc_sight_limits();
    reset_owner_and_routes();
    REQUIRE( player_character.is_blind() );
    REQUIRE( player_character.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, player_character ) );
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );

    player_character.remove_effect( effect_blind_local );
    player_character.setpos( here, avatar_origin );
    player_character.recalc_sight_limits();
    defender.remove_effect( effect_sleep );
    defender.recalc_sight_limits();
    reset_owner_and_routes();

    defender.add_effect( effect_sleep, 1_hours );
    defender.recalc_sight_limits();
    REQUIRE( defender.in_sleep_state() );
    CHECK( defender.sees_without_clairvoyance( here, scout ) );
    CHECK( scout.sees_without_clairvoyance( here, defender ) );
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );

    defender.set_mutation( trait_SEESLEEP );
    defender.recalc_sight_limits();
    reset_owner_and_routes();
    REQUIRE( defender.in_sleep_state() );
    REQUIRE( defender.has_trait( trait_SEESLEEP ) );
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 1 );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );

    reset_owner_and_routes();
    defender.setpos( here, tripoint_bub_ms( 57, 50, 0 ) );
    defender.add_effect( effect_narcosis, 1_hours );
    defender.recalc_sight_limits();
    REQUIRE( defender.in_sleep_state() );
    REQUIRE( defender.has_trait( trait_SEESLEEP ) );
    REQUIRE( defender.has_effect( effect_narcosis ) );
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );
    defender.remove_effect( effect_narcosis );
    defender.setpos( here, tripoint_bub_ms( 54, 50, 0 ) );
    defender.unset_mutation( trait_SEESLEEP );
    defender.recalc_sight_limits();

    defender.remove_effect( effect_sleep );
    for( npc *member : {
             &scout, &partner
         } ) {
        member->add_effect( effect_sleep, 1_hours );
        member->recalc_sight_limits();
        REQUIRE( member->in_sleep_state() );
        REQUIRE( defender.sees_without_clairvoyance( here, *member ) );
        REQUIRE( member->sees_without_clairvoyance( here, defender ) );
    }
    reset_owner_and_routes();
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );

    defender.setpos( here, tripoint_bub_ms( 57, 50, 0 ) );
    for( npc *member : {
             &scout, &partner
         } ) {
        member->remove_effect( effect_sleep );
        member->add_effect( effect_blind_local, 1_hours );
        member->recalc_sight_limits();
        REQUIRE( member->is_blind() );
        REQUIRE( defender.sees_without_clairvoyance( here, *member ) );
        REQUIRE( member->sees_without_clairvoyance( here, defender ) );
    }
    reset_owner_and_routes();
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );
    defender.setpos( here, tripoint_bub_ms( 54, 50, 0 ) );
    for( npc *member : {
             &scout, &partner
         } ) {
        member->remove_effect( effect_blind_local );
        member->recalc_sight_limits();
    }

    defender.add_effect( effect_blind_local, 1_hours );
    defender.recalc_sight_limits();
    scout.add_effect( effect_blind_local, 1_hours );
    scout.recalc_sight_limits();
    reset_owner_and_routes();
    REQUIRE( defender.is_blind() );
    REQUIRE( scout.is_blind() );
    CHECK_FALSE( defender.sees_without_clairvoyance( here, scout ) );
    CHECK_FALSE( scout.sees_without_clairvoyance( here, defender ) );
    CHECK( partner.sees_without_clairvoyance( here, defender ) );
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );
    REQUIRE( bandit_live_world::record_live_covert_visible_defenders() == 1 );
    const bandit_live_world::site_record &observed_site = live_state.sites.front();
    const auto visible_defenders = std::find_if(
                                       observed_site.active_outing.observations.begin(),
                                       observed_site.active_outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.fact_key.rfind( "visible-defenders:", 0 ) == 0;
    } );
    REQUIRE( visible_defenders != observed_site.active_outing.observations.end() );
    CHECK( visible_defenders->kind ==
           bandit_live_world::sortie_observation_kind::certainty );
    CHECK( visible_defenders->observer_id == partner.getID() );
    CHECK( visible_defenders->share_state ==
           bandit_live_world::sortie_observation_share_state::observer_private );
    CHECK( visible_defenders->defender_ids == std::vector<std::string> {
        "npc:" + std::to_string( defender.getID().get_value() )
    } );
    const bool hidden_scout_has_gun = partner.get_wielded_item() &&
                                      partner.get_wielded_item()->is_gun();
    const float hidden_defender_threat =
        partner.evaluate_character_threat_without_perception_fuzz(
            defender, hidden_scout_has_gun, true );
    const int hidden_defender_power = std::clamp( static_cast<int>( std::ceil(
                                          std::max( 0.0f, hidden_defender_threat ) /
                                          NPC_DANGER_VERY_LOW ) ), 1, 10 );
    CHECK( visible_defenders->observed_power_low == hidden_defender_power );
    CHECK( visible_defenders->observed_power_high == hidden_defender_power );
    CHECK( std::none_of( observed_site.active_outing.observations.begin(),
                         observed_site.active_outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } ) );

    defender.remove_effect( effect_blind_local );
    defender.recalc_sight_limits();
    scout.remove_effect( effect_blind_local );
    scout.recalc_sight_limits();
    for( const tripoint_bub_ms &position : defender_cover ) {
        here.ter_set( position, ter_t_wall );
    }
    here.invalidate_map_cache( player_character.posz() );
    here.build_map_cache( player_character.posz(), true );
    reset_owner_and_routes();
    REQUIRE_FALSE( defender.is_blind() );
    REQUIRE( defender.pos_bub( here ) == tripoint_bub_ms( 54, 50, 0 ) );
    REQUIRE( scout.pos_bub( here ) == tripoint_bub_ms( 58, 50, 0 ) );
    REQUIRE( here.ter( tripoint_bub_ms( 56, 50, 0 ) ) == ter_t_wall );
    CHECK_FALSE( defender.sees_without_clairvoyance( here, scout ) );
    CHECK_FALSE( scout.sees_without_clairvoyance( here, defender ) );
    owner_before = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );

    for( std::size_t index = 0; index < defender_cover.size(); ++index ) {
        here.ter_set( defender_cover[index],
                      original_terrain[avatar_cover.size() + index].second );
    }
    here.invalidate_map_cache( player_character.posz() );
    here.build_map_cache( player_character.posz(), true );
    reset_owner_and_routes();
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
    REQUIRE( bandit_live_world::burn_live_covert_scouts() == 1 );
    const bandit_live_world::site_record &burned_site = live_state.sites.front();
    const auto burn_observation = std::find_if(
                                      burned_site.active_outing.observations.begin(),
                                      burned_site.active_outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } );
    REQUIRE( burn_observation != burned_site.active_outing.observations.end() );
    const std::string defender_id = "npc:" + std::to_string( defender.getID().get_value() );
    CHECK( burn_observation->defender_ids == std::vector<std::string> { defender_id } );
    CHECK( std::find( burn_observation->defender_ids.begin(),
                      burn_observation->defender_ids.end(), "avatar" ) ==
           burn_observation->defender_ids.end() );
    const bool scout_has_gun = scout.get_wielded_item() &&
                               scout.get_wielded_item()->is_gun();
    const float deterministic_threat =
        scout.evaluate_character_threat_without_perception_fuzz(
            defender, scout_has_gun, true );
    const int expected_power = std::clamp( static_cast<int>( std::ceil(
            std::max( 0.0f, deterministic_threat ) /
            NPC_DANGER_VERY_LOW ) ), 1, 10 );
    CHECK( burn_observation->observed_power_low == expected_power );
    CHECK( burn_observation->observed_power_high == expected_power );
    const tripoint_abs_omt egress_omt =
        live_state.sites.front().active_outing.local_handoff.egress_omt;
    for( const npc *member : {
             &scout, &partner
         } ) {
        CHECK( member->goal == egress_omt );
        CHECK( member->is_travelling() );
        CHECK_FALSE( member->omt_path.empty() );
    }
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
}

TEST_CASE( "loaded_covert_scout_records_only_visible_owned_outward_wealth_cues",
           "[npc][bandit][covert][vehicle_cue][infrastructure_cue][cargo_handling_cue]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    clear_vehicles();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 45, 45, 0 ) );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const tripoint_abs_omt watch_omt = scout.pos_abs_omt();
    const tripoint_abs_ms watch_origin = project_to<coords::ms>( watch_omt );
    const tripoint_abs_ms scout_abs( watch_origin.x() + 2 * SEEX - 2,
                                     watch_origin.y() + SEEY, watch_origin.z() );
    const tripoint_abs_ms partner_abs( scout_abs.x(), scout_abs.y() + 1, scout_abs.z() );
    scout.setpos( here, here.get_bub( scout_abs ) );
    partner.setpos( here, here.get_bub( partner_abs ) );
    REQUIRE( scout.pos_abs_omt() == watch_omt );
    REQUIRE( partner.pos_abs_omt() == watch_omt );

    const std::vector<character_id> generated_ids = { scout.getID(), partner.getID() };
    on_out_of_scope cleanup( [generated_ids]() {
        clear_vehicles();
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    const tripoint_abs_omt target_omt = live_state.sites.front().active_outing.target_omt;
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "vehicle wealth target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    const tripoint_abs_ms target_origin = project_to<coords::ms>( target_omt );
    const tripoint_bub_ms target_vehicle_position = here.get_bub(
                tripoint_abs_ms( target_origin.x(), scout_abs.y(), target_origin.z() ) );
    REQUIRE( here.inbounds( target_vehicle_position ) );
    const tripoint_bub_ms outside_vehicle_position = here.get_bub(
                tripoint_abs_ms( watch_origin.x() + 4, scout_abs.y(), watch_origin.z() ) );
    REQUIRE( here.inbounds( outside_vehicle_position ) );

    vehicle *outside = here.add_vehicle(
                           vehicle_prototype_test_shopping_cart, outside_vehicle_position,
                           0_degrees, 0, veh_spawn_status::UNDAMAGED );
    REQUIRE( outside != nullptr );
    outside->set_owner( faction_your_followers );
    const std::string pristine = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == pristine );
    here.destroy_vehicle( outside );

    vehicle *target_vehicle = here.add_vehicle(
                                  vehicle_prototype_test_shopping_cart,
                                  target_vehicle_position, 0_degrees, 0,
                                  veh_spawn_status::UNDAMAGED );
    REQUIRE( target_vehicle != nullptr );
    REQUIRE( target_vehicle->pos_abs_omt() == target_omt );
    CHECK_FALSE( target_vehicle->has_owner() );
    CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == pristine );

    target_vehicle->set_owner( faction_your_followers );
    const efftype_id effect_blind_local( "blind" );
    for( npc *observer : {
             &scout, &partner
         } ) {
        observer->add_effect( effect_blind_local, 1_hours );
        observer->recalc_sight_limits();
        REQUIRE( observer->is_blind() );
    }
    CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == pristine );
    for( npc *observer : {
             &scout, &partner
         } ) {
        observer->remove_effect( effect_blind_local );
        observer->recalc_sight_limits();
    }
    REQUIRE( std::any_of( target_vehicle->get_points().begin(),
                          target_vehicle->get_points().end(), [&scout, &here](
    const tripoint_abs_ms & point ) {
        return here.inbounds( point ) && scout.sees( here, here.get_bub( point ) );
    } ) );
    CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
    REQUIRE( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 1 );
    REQUIRE( live_state.sites.front().active_outing.observations.size() == 1 );
    const bandit_live_world::sortie_observation &cue =
        live_state.sites.front().active_outing.observations.front();
    CHECK( cue.state_key == "wealth-cue:vehicle" );
    CHECK( cue.source_id == "vehicle-origin:" + target_vehicle->pos_abs().to_string() );
    CHECK( cue.source_omt == target_omt );
    CHECK( cue.observer_id == scout.getID() );
    CHECK( cue.share_state ==
           bandit_live_world::sortie_observation_share_state::observer_private );
    CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );
    here.destroy_vehicle( target_vehicle );

    const auto reset_live_outing = [&]() {
        live_state.sites.clear();
        live_state.sites.push_back( make_live_covert_optics_site(
                                        scout, partner, current_minutes ) );
    };
    const auto target_appliance = [&]( const vpart_id & part_id ) {
        REQUIRE( place_appliance( here, target_vehicle_position, part_id,
                                  player_character ) );
        vehicle *result = veh_pointer_or_null( here.veh_at( target_vehicle_position ) );
        REQUIRE( result != nullptr );
        REQUIRE( result->is_appliance() );
        REQUIRE( result->get_owner() == faction_your_followers );
        return result;
    };

    reset_live_outing();
    vehicle *lamp = target_appliance( vpart_ap_test_standing_lamp );
    const std::string before_lamp_probe = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );
    CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_lamp_probe );
    here.destroy_vehicle( lamp );

    reset_live_outing();
    vehicle *unowned_solar = target_appliance( vpart_ap_ground_solar_panel );
    unowned_solar->set_owner( faction_id::NULL_ID() );
    const std::string before_unowned_probe = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_unowned_probe );
    here.destroy_vehicle( unowned_solar );

    reset_live_outing();
    vehicle *broken_solar = target_appliance( vpart_ap_ground_solar_panel );
    broken_solar->set_hp( broken_solar->part( 0 ), 0, false );
    REQUIRE( broken_solar->part( 0 ).is_broken() );
    const std::string before_broken_probe = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_broken_probe );
    here.destroy_vehicle( broken_solar );

    reset_live_outing();
    REQUIRE( place_appliance( here, outside_vehicle_position, vpart_ap_ground_solar_panel,
                              player_character ) );
    vehicle *outside_solar = veh_pointer_or_null( here.veh_at( outside_vehicle_position ) );
    REQUIRE( outside_solar != nullptr );
    const std::string before_outside_probe = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_outside_probe );
    here.destroy_vehicle( outside_solar );

    const std::vector<std::pair<vpart_id, vpart_bitflags>> generation_parts = {
        { vpart_ap_ground_solar_panel, VPFLAG_SOLAR_PANEL },
        { vpart_ap_wind_turbine, VPFLAG_WIND_TURBINE },
        { vpart_ap_water_wheel, VPFLAG_WATER_WHEEL }
    };
    for( const auto &[part_id, feature] : generation_parts ) {
        reset_live_outing();
        vehicle *generation = target_appliance( part_id );
        const auto available_parts = generation->get_avail_parts( feature );
        REQUIRE( available_parts.begin() != available_parts.end() );
        const tripoint_abs_ms generation_part_position = available_parts.begin()->pos_abs();
        REQUIRE( scout.sees( here, target_vehicle_position ) );
        CHECK( bandit_live_world::record_live_covert_vehicle_wealth_cues() == 0 );

        for( npc *observer : {
                 &scout, &partner
             } ) {
            observer->add_effect( effect_blind_local, 1_hours );
            observer->recalc_sight_limits();
        }
        const std::string before_blind_probe = serialize_live_world_for_optics_test( live_state );
        CHECK( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 0 );
        CHECK( serialize_live_world_for_optics_test( live_state ) == before_blind_probe );
        for( npc *observer : {
                 &scout, &partner
             } ) {
            observer->remove_effect( effect_blind_local );
            observer->recalc_sight_limits();
        }

        REQUIRE( bandit_live_world::record_live_covert_generation_infrastructure_cues() == 1 );
        REQUIRE( live_state.sites.front().active_outing.observations.size() == 1 );
        const bandit_live_world::sortie_observation &infrastructure_cue =
            live_state.sites.front().active_outing.observations.front();
        CHECK( infrastructure_cue.state_key == "wealth-cue:infrastructure" );
        CHECK( infrastructure_cue.source_id ==
               "generation-part:" + generation_part_position.to_string() );
        CHECK( infrastructure_cue.source_omt == target_omt );
        CHECK( infrastructure_cue.observer_id == scout.getID() );
        CHECK( infrastructure_cue.share_state ==
               bandit_live_world::sortie_observation_share_state::observer_private );
        here.destroy_vehicle( generation );
    }

    reset_live_outing();
    const tripoint_bub_ms avatar_before_cargo = player_character.pos_bub( here );
    const tripoint_bub_ms avatar_near_cargo( target_vehicle_position.x() - 20,
            target_vehicle_position.y() + 8, target_vehicle_position.z() );
    REQUIRE( here.inbounds( avatar_near_cargo ) );
    player_character.setpos( here, avatar_near_cargo );
    on_out_of_scope restore_avatar_after_cargo( [&player_character, &here, avatar_before_cargo]() {
        player_character.setpos( here, avatar_before_cargo );
    } );
    npc &cargo_handler = spawn_npc( target_vehicle_position.xy(), "thug" );
    const character_id cargo_handler_id = cargo_handler.getID();
    on_out_of_scope remove_cargo_handler( [cargo_handler_id]() {
        g->remove_npc( cargo_handler_id );
        overmap_buffer.remove_npc( cargo_handler_id );
    } );
    REQUIRE( cargo_handler.is_active() );
    REQUIRE_FALSE( cargo_handler.is_dead() );
    REQUIRE( cargo_handler.pos_abs_omt() == target_omt );

    cargo_handler.set_fac( faction_your_followers );
    REQUIRE( cargo_handler.get_fac_id() == faction_your_followers );
    REQUIRE( cargo_handler.activity.id() != ACT_MOVE_LOOT );
    const std::string before_non_job_probe = serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_cargo_handling_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_non_job_probe );

    cargo_handler.assign_activity( zone_sort_activity_actor() );
    REQUIRE( cargo_handler.activity.id() == ACT_MOVE_LOOT );
    cargo_handler.set_fac( faction_id::NULL_ID() );
    const std::string before_unowned_handler_probe =
        serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_cargo_handling_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_unowned_handler_probe );
    cargo_handler.set_fac( faction_your_followers );

    for( npc *observer : {
             &scout, &partner
         } ) {
        observer->add_effect( effect_blind_local, 1_hours );
        observer->recalc_sight_limits();
    }
    const std::string before_blind_handler_probe =
        serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_cargo_handling_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_blind_handler_probe );
    for( npc *observer : {
             &scout, &partner
         } ) {
        observer->remove_effect( effect_blind_local );
        observer->recalc_sight_limits();
    }

    cargo_handler.activity = player_activity();
    REQUIRE( cargo_handler.activity.id() != ACT_MOVE_LOOT );
    npc &outside_cargo_handler = spawn_npc( outside_vehicle_position.xy(), "thug" );
    outside_cargo_handler.set_fac( faction_your_followers );
    outside_cargo_handler.assign_activity( zone_sort_activity_actor() );
    const character_id outside_cargo_handler_id = outside_cargo_handler.getID();
    on_out_of_scope remove_outside_cargo_handler( [outside_cargo_handler_id]() {
        g->remove_npc( outside_cargo_handler_id );
        overmap_buffer.remove_npc( outside_cargo_handler_id );
    } );
    REQUIRE( outside_cargo_handler.is_active() );
    REQUIRE( outside_cargo_handler.pos_abs_omt() == watch_omt );
    const std::string before_outside_handler_probe =
        serialize_live_world_for_optics_test( live_state );
    CHECK( bandit_live_world::record_live_covert_cargo_handling_cues() == 0 );
    CHECK( serialize_live_world_for_optics_test( live_state ) == before_outside_handler_probe );
    for( npc *observer : {
             &scout, &partner
         } ) {
        observer->set_fac( faction_id( "hells_raiders" ) );
        observer->set_attitude( NPCATT_NULL );
        observer->hit_by_player = false;
    }
    cargo_handler.assign_activity( zone_sort_activity_actor() );
    REQUIRE( cargo_handler.pos_abs_omt() == target_omt );
    REQUIRE( cargo_handler.is_active() );
    REQUIRE( cargo_handler.get_fac_id() == faction_your_followers );
    REQUIRE( cargo_handler.activity.id() == ACT_MOVE_LOOT );
    REQUIRE( here.inbounds( cargo_handler.pos_bub( here ) ) );
    REQUIRE( scout.sees( here, cargo_handler.pos_bub( here ) ) );
    REQUIRE( scout.sees_without_clairvoyance( here, cargo_handler ) );
    REQUIRE( scout.is_active() );
    REQUIRE( scout.pos_abs_omt() == watch_omt );
    REQUIRE( scout.clairvoyance() == 0 );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( bandit_live_world::current_external_simulation_cursor(
                 live_state.sites.front() ) );

    const time_point cargo_poll_start = calendar::turn;
    on_out_of_scope restore_cargo_poll_time( [cargo_poll_start]() {
        set_time( cargo_poll_start );
    } );
    REQUIRE( bandit_live_world::record_live_covert_cargo_handling_cues() == 1 );
    REQUIRE( live_state.sites.front().active_outing.observations.size() == 1 );
    const bandit_live_world::sortie_observation &cargo_cue =
        live_state.sites.front().active_outing.observations.front();
    CHECK( cargo_cue.state_key == "wealth-cue:cargo-handling" );
    CHECK( cargo_cue.source_id == "cargo-handler:npc:" +
           std::to_string( cargo_handler.getID().get_value() ) );
    CHECK( cargo_cue.source_omt == target_omt );
    CHECK( cargo_cue.observer_id == scout.getID() );
    CHECK( cargo_cue.share_state ==
           bandit_live_world::sortie_observation_share_state::observer_private );
    CHECK( bandit_live_world::record_live_covert_cargo_handling_cues() == 0 );

    calendar::turn += 31_minutes;
    REQUIRE( bandit_live_world::record_live_covert_cargo_handling_cues() == 1 );
    calendar::turn += 31_minutes;
    REQUIRE( bandit_live_world::record_live_covert_cargo_handling_cues() == 1 );
    REQUIRE( live_state.sites.front().active_outing.observations.size() == 3 );
    const std::string stable_source = "cargo-handler:npc:" +
                                      std::to_string( cargo_handler.getID().get_value() );
    std::set<int> cargo_buckets;
    for( const bandit_live_world::sortie_observation &observation :
         live_state.sites.front().active_outing.observations ) {
        CHECK( observation.source_id == stable_source );
        CHECK( observation.state_key == "wealth-cue:cargo-handling" );
        CHECK( observation.share_state ==
               bandit_live_world::sortie_observation_share_state::observer_private );
        cargo_buckets.insert( observation.bucket_start_minutes );
    }
    CHECK( cargo_buckets.size() == 3 );
    CHECK( *cargo_buckets.rbegin() - *cargo_buckets.begin() >= 60 );
}

TEST_CASE( "live_covert_burn_tracks_environmental_visibility_changes",
           "[npc][bandit][covert_burn][live_egress]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();

    const time_point original_time = calendar::turn;
    on_out_of_scope restore_time( [original_time]() {
        set_time( original_time );
    } );
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 10, 10, 0 ) );
    npc &defender = spawn_npc( point_bub_ms( 8, 50 ), "test_talker" );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    defender.set_fac( faction_your_followers );
    REQUIRE( defender.is_player_ally() );
    REQUIRE( defender.is_active() );
    REQUIRE( scout.pos_abs_omt() == partner.pos_abs_omt() );

    const std::vector<character_id> generated_ids = {
        defender.getID(), scout.getID(), partner.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    const efftype_id effect_blind_local( "blind" );
    player_character.add_effect( effect_blind_local, 1_days );
    player_character.recalc_sight_limits();
    on_out_of_scope restore_avatar_sight( [&player_character, &effect_blind_local]() {
        player_character.remove_effect( effect_blind_local );
        player_character.recalc_sight_limits();
    } );
    REQUIRE( player_character.is_blind() );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    REQUIRE( bandit_live_world::current_external_simulation_cursor(
                 live_state.sites.front() ) );
    const tripoint_abs_omt target_omt = live_state.sites.front().active_outing.target_omt;
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "environmental optics camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    const bandit_live_world::world_state pristine_world = live_state;
    const auto reset_owner_and_routes = [&]() {
        live_state = pristine_world;
        for( npc *member : {
                 &scout, &partner
             } ) {
            member->goto_to_this_pos = std::nullopt;
            member->clear_ai_guard_pos();
            member->path.clear();
            member->goal = npc::no_goal_point;
            member->omt_path.clear();
            member->set_mission( NPC_MISSION_GUARD );
        }
    };
    const auto refresh_visibility = [&]( const time_point & when ) {
        set_time( when );
        g->reset_light_level();
        here.invalidate_visibility_cache();
        here.update_visibility_cache( player_character.posz() );
        here.invalidate_map_cache( player_character.posz() );
        here.build_map_cache( player_character.posz() );
        here.invalidate_visibility_cache();
        here.update_visibility_cache( player_character.posz() );
        here.invalidate_map_cache( player_character.posz() );
        here.build_map_cache( player_character.posz() );
        for( Character *actor : {
                 static_cast<Character *>( &player_character ),
                 static_cast<Character *>( &defender ),
                 static_cast<Character *>( &scout ),
                 static_cast<Character *>( &partner )
             } ) {
            actor->recalc_sight_limits();
        }
    };
    const auto require_no_burn = [&]() {
        const std::string owner_before = serialize_live_world_for_optics_test( live_state );
        CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
        CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before );
    };

    const time_point fixture_noon = calendar::turn;
    const time_point midnight = fixture_noon + 12_hours;
    reset_owner_and_routes();
    {
        scoped_weather_override clear_weather( WEATHER_CLEAR );
        refresh_visibility( midnight );
        REQUIRE_FALSE( defender.sees_without_clairvoyance( here, scout ) );
        REQUIRE_FALSE( scout.sees_without_clairvoyance( here, defender ) );
        require_no_burn();
    }

    const weather_type_id fog( "fog" );
    REQUIRE( fog.is_valid() );
    const time_point fog_transition_time = sunset( fixture_noon + 1_days ) - 5_minutes;
    {
        scoped_weather_override clear_weather( WEATHER_CLEAR );
        refresh_visibility( fog_transition_time );
        REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
        REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
    }
    {
        scoped_weather_override fog_weather( fog );
        refresh_visibility( fog_transition_time );
        REQUIRE_FALSE( defender.sees_without_clairvoyance( here, scout ) );
        REQUIRE_FALSE( scout.sees_without_clairvoyance( here, defender ) );
        require_no_burn();
    }

    {
        scoped_weather_override clear_weather( WEATHER_CLEAR );
        refresh_visibility( fixture_noon + 2_days );
        REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
        REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
        REQUIRE( bandit_live_world::burn_live_covert_scouts() == 1 );
        const tripoint_abs_omt egress_omt =
            live_state.sites.front().active_outing.local_handoff.egress_omt;
        for( const npc *member : {
                 &scout, &partner
             } ) {
            CHECK( member->goal == egress_omt );
            CHECK( member->is_travelling() );
            CHECK_FALSE( member->omt_path.empty() );
        }
        CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
    }
}

TEST_CASE( "live_covert_burn_avoids_pair_owned_soft_danger_evidence",
           "[npc][bandit][covert_burn][live_egress]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    npc &scout = spawn_npc( player_character.pos_bub().xy() + point::south, "thug" );
    npc &partner = spawn_npc( player_character.pos_bub().xy() + point::east, "thug" );
    const character_id scout_id = scout.getID();
    const character_id partner_id = partner.getID();
    on_out_of_scope remove_scouts( [scout_id, partner_id]() {
        g->remove_npc( scout_id );
        g->remove_npc( partner_id );
        overmap_buffer.remove_npc( scout_id );
        overmap_buffer.remove_npc( partner_id );
    } );
    REQUIRE( scout.pos_abs_omt() == player_character.pos_abs_omt() );
    REQUIRE( partner.pos_abs_omt() == player_character.pos_abs_omt() );
    REQUIRE( player_character.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, player_character ) );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    live_state = bandit_live_world::world_state();

    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    const tripoint_abs_omt watch_omt = scout.pos_abs_omt();
    const tripoint_abs_omt approach_omt( watch_omt.x() - 1, watch_omt.y(), watch_omt.z() );
    const tripoint_abs_omt anchor_omt( watch_omt.x() - 2, watch_omt.y(), watch_omt.z() );
    const tripoint_abs_omt target_omt( watch_omt.x() + 3, watch_omt.y(), watch_omt.z() );

    bandit_live_world::site_record site;
    site.site_id = "soft-danger-live-burn-site";
    site.anchor = anchor_omt;
    site.footprint = { anchor_omt };
    site.living_total = 2;
    site.members.push_back( { scout_id, "thug", scout.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    site.members.push_back( { partner_id, "thug", partner.pos_abs(),
                              bandit_live_world::member_state::local_contact, false, "" } );
    bandit_live_world::active_outing_state &outing = site.active_outing;
    outing.schema_version = 10;
    outing.kind = bandit_live_world::outing_kind::structural_sortie;
    outing.activity_id = "soft-danger-live-burn-outing";
    outing.camp_id = site.site_id;
    outing.generation = 1;
    outing.member_ids = { scout_id, partner_id };
    outing.leader_id = scout_id;
    outing.shared_route = { anchor_omt, approach_omt, watch_omt, approach_omt, anchor_omt };
    outing.waypoint_index = 2;
    outing.target_id = "soft-danger-target";
    outing.target_omt = target_omt;
    outing.target_lead_revision = 1;
    outing.job_type = "scout";
    outing.phase = bandit_live_world::scout_phase::observing;
    outing.owner = bandit_live_world::simulation_owner::local;
    outing.handoff_epoch = 1;
    outing.started_minutes = current_minutes - 2;
    outing.local_contact_minutes = current_minutes - 1;
    outing.last_progress_minutes = current_minutes - 1;
    outing.last_advanced_minutes = current_minutes - 1;
    outing.target_footprint = { target_omt };
    outing.selected_watch_kind = bandit_live_world::structural_watch_kind::exact;
    outing.selected_watch_omt = watch_omt;
    outing.selected_watch_route_cost = 2;
    outing.local_handoff.activity_id = outing.activity_id;
    outing.local_handoff.activity_generation = outing.generation;
    outing.local_handoff.handoff_epoch = outing.handoff_epoch;
    outing.local_handoff.waypoint_index = outing.waypoint_index;
    outing.local_handoff.phase = outing.phase;
    outing.local_handoff.route_position = watch_omt;
    outing.local_handoff.approach_from = approach_omt;
    outing.local_handoff.egress_omt = approach_omt;
    outing.local_handoff.cohesion_leader_id = scout_id;
    outing.local_handoff.cohesion_assembled = true;
    outing.local_handoff.committed_minutes = current_minutes - 1;
    const tripoint_abs_ms watch_origin = project_to<coords::ms>( watch_omt );
    const tripoint_abs_ms scout_entry( watch_origin.x() + 8, watch_origin.y() + 8,
                                       watch_origin.z() );
    const tripoint_abs_ms partner_entry( watch_origin.x() + 10, watch_origin.y() + 8,
                                         watch_origin.z() );
    outing.local_handoff.members = {
        {
            scout_id, scout.pos_abs(), scout_entry,
            tripoint_abs_ms( scout_entry.x(), scout_entry.y() + 1, scout_entry.z() ),
            scout_entry, 100, false
        },
        {
            partner_id, partner.pos_abs(), partner_entry,
            tripoint_abs_ms( partner_entry.x(), partner_entry.y() + 1, partner_entry.z() ),
            partner_entry, 100, false
        }
    };
    outing.local_handoff.cohesion_best_staging_distances.assign(
        outing.local_handoff.members.size(), 0 );
    REQUIRE( bandit_live_world::structural_watch_shared_route_is_canonical(
                 outing.shared_route, site.anchor, outing.selected_watch_omt,
                 outing.target_footprint ) );
    REQUIRE( bandit_live_world::current_external_simulation_cursor( site ) );
    live_state.sites.push_back( std::move( site ) );

    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "soft danger target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    const bandit_live_world::world_state pristine_world = live_state;
    const auto reset_member_route = []( npc & member ) {
        member.goto_to_this_pos = std::nullopt;
        member.clear_ai_guard_pos();
        member.path.clear();
        member.goal = npc::no_goal_point;
        member.omt_path.clear();
        member.set_mission( NPC_MISSION_GUARD );
    };
    reset_member_route( scout );
    reset_member_route( partner );

    REQUIRE( bandit_live_world::burn_live_covert_scouts() == 1 );
    bandit_live_world::site_record &baseline_site = live_state.sites.front();
    REQUIRE( baseline_site.active_outing.phase ==
             bandit_live_world::scout_phase::burned_withdrawal );
    const tripoint_abs_omt baseline_egress =
        baseline_site.active_outing.local_handoff.egress_omt;
    REQUIRE_FALSE( baseline_site.active_outing.current_covert_egress_route_omts.empty() );
    CHECK( std::find( baseline_site.active_outing.current_covert_egress_route_omts.begin(),
                      baseline_site.active_outing.current_covert_egress_route_omts.end(),
                      baseline_egress ) !=
           baseline_site.active_outing.current_covert_egress_route_omts.end() );
    for( const npc *member : {
             &scout, &partner
         } ) {
        CHECK( member->goal == baseline_egress );
        CHECK( member->is_travelling() );
        CHECK_FALSE( member->omt_path.empty() );
    }
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );

    live_state = pristine_world;
    reset_member_route( scout );
    reset_member_route( partner );
    bandit_live_world::site_record &soft_danger_site = live_state.sites.front();
    bandit_live_world::sortie_observation soft_danger;
    soft_danger.fact_key = "soft-danger:baseline-egress";
    soft_danger.summary = "one defender visually confirmed at the baseline egress";
    soft_danger.confidence = 90;
    soft_danger.observed_minutes = current_minutes;
    soft_danger.kind = bandit_live_world::sortie_observation_kind::certainty;
    soft_danger.state_key = "defender-present";
    soft_danger.record_schema_version = 1;
    soft_danger.source_id = "defender:baseline-egress";
    soft_danger.sense = bandit_live_world::sortie_observation_sense::visual;
    soft_danger.observer_id = scout_id;
    soft_danger.source_omt = baseline_egress;
    soft_danger.receiver_omt = watch_omt;
    soft_danger.bucket_start_minutes = current_minutes - current_minutes % 30;
    soft_danger.strength = 4;
    soft_danger.visual_quality = 3;
    soft_danger.defender_ids = { "defender:baseline" };
    soft_danger.simultaneity_start_minutes = current_minutes;
    soft_danger.simultaneity_end_minutes = current_minutes;
    soft_danger.observed_power_low = 50;
    soft_danger.observed_power_high = 100;
    soft_danger.target_revision = soft_danger_site.active_outing.target_lead_revision;
    soft_danger.uncertainty_radius_omt = 0;
    soft_danger.expiry_minutes = current_minutes + 60;
    soft_danger.share_state = bandit_live_world::sortie_observation_share_state::shared;
    const std::optional<bandit_live_world::simulation_advance_cursor> observation_cursor =
        bandit_live_world::current_external_simulation_cursor( soft_danger_site );
    REQUIRE( observation_cursor );
    const bandit_live_world::sortie_observation_effect recorded =
        bandit_live_world::record_active_typed_observations(
            soft_danger_site, *observation_cursor, scout_id,
            soft_danger_site.active_outing.target_lead_revision, { soft_danger },
            current_minutes );
    REQUIRE( recorded.valid );
    REQUIRE( recorded.inserted == 1 );
    REQUIRE( soft_danger_site.active_outing.observations.size() == 1 );

    REQUIRE( bandit_live_world::burn_live_covert_scouts() == 1 );
    REQUIRE( soft_danger_site.active_outing.phase ==
             bandit_live_world::scout_phase::burned_withdrawal );
    const tripoint_abs_omt selected_egress =
        soft_danger_site.active_outing.local_handoff.egress_omt;
    CHECK( selected_egress != baseline_egress );
    CHECK( std::find( soft_danger_site.active_outing.current_covert_egress_route_omts.begin(),
                      soft_danger_site.active_outing.current_covert_egress_route_omts.end(),
                      baseline_egress ) ==
           soft_danger_site.active_outing.current_covert_egress_route_omts.end() );
    for( const npc *member : {
             &scout, &partner
         } ) {
        CHECK( member->goal == selected_egress );
        CHECK( member->is_travelling() );
        CHECK_FALSE( member->omt_path.empty() );
        CHECK( std::find( member->omt_path.begin(), member->omt_path.end(), baseline_egress ) ==
               member->omt_path.end() );
    }
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );
}

static void acquire_profile_pair_at_current_poses( bandit_live_world::site_record &site,
        int current_minutes );

TEST_CASE( "live_covert_burn_yields_to_actor_visible_field_survival",
           "[npc][bandit][covert_burn][simultaneous_burn_survival_hazard]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 10, 10, 0 ) );
    npc &defender = spawn_npc( point_bub_ms( 54, 50 ), "test_talker" );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    defender.set_fac( faction_your_followers );
    REQUIRE( defender.is_player_ally() );
    REQUIRE( defender.is_active() );
    REQUIRE( scout.pos_abs_omt() == partner.pos_abs_omt() );
    REQUIRE_FALSE( scout.is_immune_field( fd_acid ) );

    const std::vector<character_id> generated_ids = {
        defender.getID(), scout.getID(), partner.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    REQUIRE_FALSE( player_character.sees_without_clairvoyance( here, scout ) );
    REQUIRE_FALSE( scout.sees_without_clairvoyance( here, player_character ) );
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    REQUIRE( bandit_live_world::current_external_simulation_cursor( site ) );
    const std::string activity_id = site.active_outing.activity_id;
    const int generation = site.active_outing.generation;
    const std::string target_id = site.active_outing.target_id;
    const tripoint_abs_omt target_omt = site.active_outing.target_omt;
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "survival hazard target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );
    REQUIRE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    REQUIRE( partner.has_ecology_covert_noncombat_relationship( player_character ) );

    // A snapshot without the corresponding actor leases cannot commit a
    // burn. Acquire the actual pair before applying the measured hazard.
    acquire_profile_pair_at_current_poses( site, current_minutes - 1 );
    const tripoint_bub_ms origin = scout.pos_bub( here );
    const tripoint_abs_ms origin_abs = scout.pos_abs();
    const tripoint_bub_ms expected_escape = origin + tripoint::north;
    const int hazard_case = GENERATE( 0, 1, 2 );
    CAPTURE( hazard_case );
    if( hazard_case == 0 ) {
        here.add_field( origin, fd_acid, 3 );
        for( const tripoint_bub_ms &candidate : here.points_in_radius( origin, 1 ) ) {
            if( candidate != origin && candidate != expected_escape &&
                candidate != partner.pos_bub( here ) ) {
                here.add_field( candidate, fd_acid, 1 );
            }
        }
        REQUIRE_FALSE( scout.sees_dangerous_field( expected_escape ) );
    } else if( hazard_case == 1 ) {
        here.add_field( origin, fd_acid, 3 );
        for( const tripoint_bub_ms &candidate : here.points_in_radius( origin, 1 ) ) {
            if( candidate != origin && candidate != partner.pos_bub( here ) ) {
                here.add_field( candidate, fd_acid,
                                candidate == expected_escape ? 1 : 2 );
            }
        }
        REQUIRE( scout.sees_dangerous_field( expected_escape ) );
    }
    REQUIRE( scout.sees_dangerous_field( origin ) == ( hazard_case != 2 ) );
    REQUIRE( scout.can_move_to_ignoring_danger( expected_escape, true ) );

    for( npc *member : {
             &scout, &partner
         } ) {
        member->goto_to_this_pos = std::nullopt;
        member->clear_ai_guard_pos();
        member->path.clear();
        member->goal = npc::no_goal_point;
        member->omt_path.clear();
        member->set_mission( NPC_MISSION_GUARD );
    }
    scout.set_moves( 1 - scout.get_speed() );
    partner.set_moves( -1000 );
    defender.set_moves( -1000 );

    bandit_live_world_probe::snapshot first_events;
    {
        bandit_live_world_probe::session event_session(
            bandit_live_world_probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        first_events = event_session.result();
    }

    REQUIRE( site.active_outing.phase ==
             bandit_live_world::scout_phase::burned_withdrawal );
    if( hazard_case != 2 ) {
        CHECK( scout.pos_bub( here ) == expected_escape );
    } else {
        const tripoint_abs_ms egress_center = project_to<coords::ms>(
                site.active_outing.local_handoff.egress_omt ) + point( SEEX, SEEY );
        CHECK( scout.pos_abs() != origin_abs );
        CHECK( rl_dist( scout.pos_abs(), egress_center ) <
               rl_dist( origin_abs, egress_center ) );
    }
    const std::size_t burn_facts = std::count_if(
                                       site.active_outing.observations.begin(),
                                       site.active_outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } );
    CHECK( burn_facts == 1 );
    // The same probe now also reports motor, ownership and observation rows.
    const auto phase_change = []( const auto &event ) {
        return event.transition == "scout_phase";
    };
    const auto &events = first_events.transition_events;
    REQUIRE( std::count_if( events.begin(), events.end(), phase_change ) == 1 );
    const auto burn = std::find_if( events.begin(), events.end(), phase_change );
    CHECK( burn->operation_id == activity_id );
    CHECK( burn->generation == generation );
    CHECK( burn->previous_phase == "observing" );
    CHECK( burn->new_phase == "burned_withdrawal" );
    CHECK( first_events.dropped_transition_events == 0 );
    CHECK( site.active_outing.activity_id == activity_id );
    CHECK( site.active_outing.generation == generation );
    CHECK( site.active_outing.target_id == target_id );
    CHECK( site.active_outing.target_omt == target_omt );
    CHECK( bandit_live_world::burn_live_covert_scouts() == 0 );

    scout.set_moves( -1000 );
    partner.set_moves( -1000 );
    defender.set_moves( -1000 );
    bandit_live_world_probe::snapshot replay_events;
    {
        bandit_live_world_probe::session event_session(
            bandit_live_world_probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        replay_events = event_session.result();
    }
    CHECK( std::none_of( replay_events.transition_events.begin(),
                         replay_events.transition_events.end(), phase_change ) );
    CHECK( replay_events.dropped_transition_events == 0 );
    CHECK( std::count_if( site.active_outing.observations.begin(),
                          site.active_outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } ) == 1 );
    CHECK( site.active_outing.activity_id == activity_id );
    CHECK( site.active_outing.generation == generation );
    CHECK( site.active_outing.target_id == target_id );
    CHECK( site.active_outing.target_omt == target_omt );
}

TEST_CASE( "visible_observer_burn_preserves_exact_covert_pair_neutrality_and_egress",
           "[npc][bandit][covert_burn][covert_disposition][natural_turn]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 10, 10, 0 ) );
    npc &defender = spawn_npc( point_bub_ms( 54, 50 ), "test_talker" );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    npc &unrelated = spawn_npc( point_bub_ms( 48, 48 ), "thug" );
    defender.set_fac( faction_your_followers );
    REQUIRE( defender.is_player_ally() );
    REQUIRE( defender.is_active() );

    const std::vector<character_id> generated_ids = {
        defender.getID(), scout.getID(), partner.getID(), unrelated.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    bandit_live_world::active_outing_state &outing = site.active_outing;
    const std::vector<character_id> exact_pair_ids = outing.member_ids;
    const std::string activity_id = outing.activity_id;
    const int generation = outing.generation;
    const std::string target_id = outing.target_id;
    const tripoint_abs_omt target_omt = outing.target_omt;

    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "visible observer target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );
    REQUIRE( overmap_buffer.is_player_camp_omt( target_omt ) );

    const auto check_pair_neutrality = [&]() {
        for( const npc *member : {
                 &scout, &partner
             } ) {
            CHECK( member->has_ecology_covert_noncombat_relationship( player_character ) );
            CHECK( member->has_ecology_covert_noncombat_relationship( defender ) );
            CHECK( member->attitude_to( player_character ) == Creature::Attitude::NEUTRAL );
            CHECK( player_character.attitude_to( *member ) == Creature::Attitude::NEUTRAL );
            CHECK( member->attitude_to( defender ) == Creature::Attitude::NEUTRAL );
            CHECK( defender.attitude_to( *member ) == Creature::Attitude::NEUTRAL );
            CHECK_FALSE( member->guaranteed_hostile() );
        }
    };

    outing.phase = bandit_live_world::scout_phase::searching;
    outing.local_handoff.phase = outing.phase;
    check_pair_neutrality();
    CHECK_FALSE( unrelated.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( unrelated.guaranteed_hostile() );

    outing.phase = bandit_live_world::scout_phase::observing;
    outing.local_handoff.phase = outing.phase;
    check_pair_neutrality();
    const efftype_id effect_blind_local( "blind" );
    defender.add_effect( effect_blind_local, 1_hours );
    defender.recalc_sight_limits();
    REQUIRE( defender.is_blind() );
    REQUIRE_FALSE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );

    const tripoint_abs_ms quiet_scout_position = scout.pos_abs();
    const tripoint_abs_ms quiet_partner_position = partner.pos_abs();
    const tripoint_abs_ms quiet_defender_position = defender.pos_abs();
    const tripoint_abs_ms quiet_unrelated_position = unrelated.pos_abs();
    for( npc *actor : {
             &scout, &partner, &defender, &unrelated
         } ) {
        actor->set_moves( -1000 );
    }
    bandit_live_world_probe::snapshot quiet_events;
    {
        bandit_live_world_probe::session event_session(
            bandit_live_world_probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        quiet_events = event_session.result();
    }
    CHECK( quiet_events.transition_events.empty() );
    CHECK( quiet_events.dropped_transition_events == 0 );
    CHECK( outing.phase == bandit_live_world::scout_phase::observing );
    CHECK( std::none_of( outing.observations.begin(), outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } ) );
    CHECK( scout.pos_abs() == quiet_scout_position );
    CHECK( partner.pos_abs() == quiet_partner_position );
    CHECK( defender.pos_abs() == quiet_defender_position );
    CHECK( unrelated.pos_abs() == quiet_unrelated_position );
    check_pair_neutrality();

    defender.remove_effect( effect_blind_local );
    defender.recalc_sight_limits();
    REQUIRE_FALSE( defender.is_blind() );
    REQUIRE( defender.sees_without_clairvoyance( here, scout ) );
    REQUIRE( scout.sees_without_clairvoyance( here, defender ) );
    for( npc *member : {
             &scout, &partner
         } ) {
        member->goto_to_this_pos = std::nullopt;
        member->clear_ai_guard_pos();
        member->path.clear();
        member->goal = npc::no_goal_point;
        member->omt_path.clear();
        member->set_mission( NPC_MISSION_GUARD );
        member->set_moves( 1 - member->get_speed() );
    }
    defender.set_moves( -1000 );
    unrelated.set_moves( -1000 );

    const tripoint_abs_ms visible_scout_position = scout.pos_abs();
    const tripoint_abs_ms visible_partner_position = partner.pos_abs();
    const tripoint_abs_ms visible_unrelated_position = unrelated.pos_abs();
    bandit_live_world_probe::snapshot burn_events;
    {
        bandit_live_world_probe::session event_session(
            bandit_live_world_probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        burn_events = event_session.result();
    }

    REQUIRE( outing.phase == bandit_live_world::scout_phase::burned_withdrawal );
    REQUIRE( burn_events.transition_events.size() == 1 );
    CHECK( burn_events.transition_events.front().operation_id == activity_id );
    CHECK( burn_events.transition_events.front().generation == generation );
    CHECK( burn_events.transition_events.front().previous_phase == "observing" );
    CHECK( burn_events.transition_events.front().new_phase == "burned_withdrawal" );
    CHECK( burn_events.dropped_transition_events == 0 );
    const std::vector<bandit_live_world::sortie_observation> burn_observations = [&outing]() {
        std::vector<bandit_live_world::sortie_observation> result;
        std::copy_if( outing.observations.begin(), outing.observations.end(),
                      std::back_inserter( result ),
        []( const bandit_live_world::sortie_observation & observation ) {
            return observation.kind == bandit_live_world::sortie_observation_kind::burn;
        } );
        return result;
    }
    ();
    REQUIRE( burn_observations.size() == 1 );
    const std::string defender_id = "npc:" + std::to_string( defender.getID().get_value() );
    CHECK( burn_observations.front().defender_ids == std::vector<std::string> { defender_id } );
    CHECK( outing.member_ids == exact_pair_ids );
    CHECK( outing.activity_id == activity_id );
    CHECK( outing.generation == generation );
    CHECK( outing.target_id == target_id );
    CHECK( outing.target_omt == target_omt );

    const tripoint_abs_omt selected_egress = outing.local_handoff.egress_omt;
    REQUIRE_FALSE( outing.current_covert_egress_route_omts.empty() );
    CHECK( std::find( outing.current_covert_egress_route_omts.begin(),
                      outing.current_covert_egress_route_omts.end(), selected_egress ) !=
           outing.current_covert_egress_route_omts.end() );
    for( const npc *member : {
             &scout, &partner
         } ) {
        CHECK( member->goal == selected_egress );
        CHECK( member->is_travelling() );
        CHECK_FALSE( member->omt_path.empty() );
    }
    CHECK( scout.pos_abs() != visible_scout_position );
    CHECK( partner.pos_abs() != visible_partner_position );
    CHECK( unrelated.pos_abs() == visible_unrelated_position );
    check_pair_neutrality();

    scout.set_moves( -1000 );
    partner.set_moves( -1000 );
    defender.set_moves( -1000 );
    unrelated.set_moves( -1000 );
    bandit_live_world_probe::snapshot replay_events;
    {
        bandit_live_world_probe::session event_session(
            bandit_live_world_probe::collection_mode::transition_events );
        process_monsters_and_npcs_turn_for_test();
        replay_events = event_session.result();
    }
    CHECK( replay_events.transition_events.empty() );
    CHECK( replay_events.dropped_transition_events == 0 );
    CHECK( outing.local_handoff.egress_omt == selected_egress );
    CHECK( std::count_if( outing.observations.begin(), outing.observations.end(),
    []( const bandit_live_world::sortie_observation & observation ) {
        return observation.kind == bandit_live_world::sortie_observation_kind::burn;
    } ) == 1 );
    check_pair_neutrality();

    scout.on_attacked( player_character );
    CHECK_FALSE( scout.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( scout.is_enemy() );
    CHECK( scout.attitude_to( player_character ) == Creature::Attitude::HOSTILE );
    CHECK( partner.has_ecology_covert_noncombat_relationship( player_character ) );
    CHECK( partner.has_ecology_covert_noncombat_relationship( defender ) );
    CHECK( partner.attitude_to( player_character ) == Creature::Attitude::NEUTRAL );
    CHECK( player_character.attitude_to( partner ) == Creature::Attitude::NEUTRAL );
    CHECK( unrelated.pos_abs() == visible_unrelated_position );
}

// The profile starts after the same authenticated handoff and physical
// assembly as production. A local snapshot alone is not an actor save lease.
static void acquire_profile_pair_at_current_poses( bandit_live_world::site_record &site,
        const int current_minutes )
{
    using namespace bandit_live_world;
    map &here = get_map();
    std::map<character_id, tripoint_abs_ms> original_positions;
    for( const auto id : site.active_outing.member_ids ) {
        const auto actor = overmap_buffer.find_npc( id );
        REQUIRE( actor );
        REQUIRE_FALSE( actor->get_bandit_live_world_projection_lease().present );
        original_positions.emplace( id, actor->pos_abs() );
    }
    // Exercise the precise save-owner refusal behind the old seven failures.
    CHECK_FALSE( persist_live_bandit_local_progress_for_test( site, site ) );
    for( const auto &[id, position] : original_positions ) {
        CHECK( overmap_buffer.find_npc( id )->pos_abs() == position );
        CHECK_FALSE( overmap_buffer.find_npc( id )->get_bandit_live_world_projection_lease().present );
    }
    auto &outing = site.active_outing;
    outing.owner = simulation_owner::abstract;
    outing.handoff_epoch = 0;
    outing.local_handoff.clear();
    for( auto &member : site.members ) {
        member.state = member_state::outbound;
    }
    const auto cursor = current_external_simulation_cursor( site );
    REQUIRE( cursor );
    std::vector<local_handoff_member_read> reads;
    for( const auto &[id, position] : original_positions ) {
        const auto actor = overmap_buffer.find_npc( id );
        reads.push_back( { id, true, false, actor->hp_percentage(), position,
                           position + point::west, position } );
    }
    const auto handoff = plan_local_pair_handoff( site, *cursor, current_minutes, reads );
    for( const auto &note : handoff.notes ) {
        INFO( note );
    }
    REQUIRE( handoff.valid );
    const auto walk_to = [&]( const character_id id, const tripoint_abs_ms & destination ) {
        const auto actor = overmap_buffer.find_npc( id );
        actor->set_moves( 100 );
        actor->move_to( here.get_bub( destination ), true );
        return actor->pos_abs() == destination && actor->get_moves() < 100;
    };
    REQUIRE( commit_local_pair_handoff( site, handoff, [&]( const auto & snapshot ) {
        return walk_to( snapshot.npc_id, snapshot.entry_position );
    }, [&]( const auto & snapshot ) {
        walk_to( snapshot.npc_id, snapshot.prior_position );
    } ) == local_handoff_commit_result::applied );
    std::vector<local_cohesion_member_read> together;
    for( const auto &[id, position] : original_positions ) {
        REQUIRE( walk_to( id, position ) );
        together.push_back( { id, true, false, position } );
    }
    const auto local_cursor = current_external_simulation_cursor( site );
    REQUIRE( local_cursor );
    const auto assembly = plan_local_pair_cohesion( site, *local_cursor, current_minutes, together );
    REQUIRE( assembly.valid );
    REQUIRE( assembly.snapshot.cohesion_assembled );
    REQUIRE( commit_local_pair_cohesion( site, assembly, false, false ) );
    REQUIRE( persist_live_bandit_local_projection_leases_for_test( site ) );
    overmap_buffer.global_state.bandit_live_world.acknowledge_persisted_crossings();
    CHECK( persist_live_bandit_local_progress_for_test( site, site ) );
    CHECK( persist_live_bandit_local_progress_for_test( site, site ) );
    for( const auto &[id, position] : original_positions ) {
        const auto actor = overmap_buffer.find_npc( id );
        CHECK( actor->pos_abs() == position );
        const auto claim = actor->get_bandit_live_world_projection_lease();
        CHECK( claim.present );
        CHECK( claim.site_id == site.site_id );
        CHECK( claim.activity_id == outing.activity_id );
        CHECK( claim.generation == outing.generation );
        auto foreign = claim;
        ++foreign.generation;
        sync_bandit_live_world_projection_lease_copies( *actor, foreign );
        CHECK_FALSE( persist_live_bandit_local_progress_for_test( site, site ) );
        CHECK( actor->pos_abs() == position );
        sync_bandit_live_world_projection_lease_copies( *actor, claim );
    }
}

TEST_CASE( "loaded_covert_pair_movement_has_bounded_route_work",
           "[npc][bandit][loaded_covert_movement_profile]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    map &here = get_map();
    avatar &player_character = get_avatar();
    player_character.setpos( here, tripoint_bub_ms( 10, 10, 0 ) );
    npc &defender = spawn_npc( point_bub_ms( 54, 50 ), "test_talker" );
    npc &scout = spawn_npc( point_bub_ms( 58, 50 ), "thug" );
    npc &partner = spawn_npc( point_bub_ms( 58, 51 ), "thug" );
    const std::vector<character_id> generated_ids = {
        defender.getID(), scout.getID(), partner.getID()
    };
    on_out_of_scope remove_generated_npcs( [generated_ids]() {
        for( const character_id id : generated_ids ) {
            g->remove_npc( id );
            overmap_buffer.remove_npc( id );
        }
    } );

    const int scenario = GENERATE( 0, 1, 2, 3 );
    CAPTURE( scenario );
    if( scenario != 0 ) {
        defender.set_fac( faction_your_followers );
        REQUIRE( defender.is_player_ally() );
    }
    REQUIRE( ( scenario == 0 ||
               ( defender.sees_without_clairvoyance( here, scout ) &&
                 scout.sees_without_clairvoyance( here, defender ) ) ) );

    bandit_live_world::world_state &live_state =
        overmap_buffer.global_state.bandit_live_world;
    const bandit_live_world::world_state previous_live_state = live_state;
    on_out_of_scope restore_live_state( [previous_live_state]() {
        overmap_buffer.global_state.bandit_live_world = previous_live_state;
    } );
    const int current_minutes = to_minutes<int>(
                                    calendar::turn - calendar::start_of_cataclysm );
    live_state = bandit_live_world::world_state();
    live_state.sites.push_back( make_live_covert_optics_site(
                                    scout, partner, current_minutes ) );
    bandit_live_world::site_record &site = live_state.sites.front();
    site.active_outing.local_handoff.members[0].staging_position = scout.pos_abs();
    site.active_outing.local_handoff.members[1].staging_position = partner.pos_abs();
    const tripoint_abs_omt target_omt = site.active_outing.target_omt;
    REQUIRE_FALSE( overmap_buffer.has_camp( target_omt ) );
    basecamp target_camp( "loaded covert profile target camp", target_omt );
    target_camp.set_owner( faction_id::NULL_ID() );
    overmap_buffer.add_camp( target_camp );
    on_out_of_scope remove_target_camp( [target_omt]() {
        overmap_buffer.remove_camp( target_omt.xy() );
    } );

    // Setup movement/ownership occurs before field injection and the measured
    // turn. The original profile's phase, solves and motion assertions remain.
    acquire_profile_pair_at_current_poses( site, current_minutes - 1 );

    if( scenario == 2 ) {
        here.add_field( scout.pos_bub( here ), fd_acid, 3 );
        REQUIRE( scout.sees_dangerous_field( scout.pos_bub( here ) ) );
    }
    for( npc *member : {
             &scout, &partner
         } ) {
        member->goto_to_this_pos = std::nullopt;
        member->clear_ai_guard_pos();
        member->path.clear();
        member->goal = npc::no_goal_point;
        member->omt_path.clear();
        member->set_mission( NPC_MISSION_GUARD );
        member->set_moves( -1000 );
    }
    defender.set_moves( -1000 );

    const std::string owner_before_probe =
        serialize_live_world_for_optics_test( live_state );
    {
        bandit_live_world_probe::session inert_session(
            bandit_live_world_probe::collection_mode::timings );
        CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before_probe );
        CHECK( inert_session.result().timings_collected );
    }
    CHECK( serialize_live_world_for_optics_test( live_state ) == owner_before_probe );

    if( scenario == 3 ) {
        process_monsters_and_npcs_turn_for_test();
        REQUIRE( site.active_outing.phase ==
                 bandit_live_world::scout_phase::burned_withdrawal );
    }
    scout.set_moves( 1 - scout.get_speed() );
    partner.set_moves( 1 - partner.get_speed() );
    defender.set_moves( -1000 );
    const tripoint_abs_ms scout_before_profile = scout.pos_abs();
    const tripoint_abs_ms partner_before_profile = partner.pos_abs();

    bandit_live_world_probe::snapshot profile;
    {
        bandit_live_world_probe::session timing_session(
            bandit_live_world_probe::collection_mode::timings );
        process_monsters_and_npcs_turn_for_test();
        profile = timing_session.result();
    }
    const auto count = [&profile]( const bandit_live_world_probe::counter target ) {
        return profile.counters[static_cast<std::size_t>( target )];
    };
    const auto samples = [&profile]( const bandit_live_world_probe::section target )
    -> const bandit_live_world_probe::latency_summary & {
        return profile.sections[static_cast<std::size_t>( target )].inclusive;
    };
    const auto valid_histogram = []( const bandit_live_world_probe::latency_summary & summary ) {
        return !summary.overflow && summary.count > 0 && summary.minimum_ns >= 0 &&
               summary.minimum_ns <= summary.p50_ns && summary.p50_ns <= summary.p95_ns &&
               summary.p95_ns <= summary.p99_ns && summary.p99_ns <= summary.maximum_ns &&
               summary.total_ns >= static_cast<std::uint64_t>( summary.minimum_ns );
    };

    const std::uint64_t overmap_solves = count(
            bandit_live_world_probe::counter::loaded_covert_overmap_route_solves );
    const std::uint64_t local_path_solves = count(
            bandit_live_world_probe::counter::loaded_covert_local_path_solves );
    INFO( "loaded covert prepass ns=" << samples(
              bandit_live_world_probe::section::loaded_covert_prepass ).total_ns );
    INFO( "loaded covert member motor ns=" << samples(
              bandit_live_world_probe::section::loaded_covert_member_motor ).total_ns );
    INFO( "overmap solves=" << overmap_solves << " local path solves=" << local_path_solves );
    CHECK_FALSE( profile.stack_overflow );
    CHECK( count( bandit_live_world_probe::counter::loaded_covert_prepass_calls ) == 1 );
    CHECK( count( bandit_live_world_probe::counter::loaded_covert_members_processed ) == 2 );
    CHECK( samples( bandit_live_world_probe::section::loaded_covert_prepass ).count == 1 );
    CHECK( samples( bandit_live_world_probe::section::loaded_covert_member_motor ).count == 2 );
    CHECK( samples(
               bandit_live_world_probe::section::loaded_covert_overmap_route_solve ).count ==
           overmap_solves );
    CHECK( samples(
               bandit_live_world_probe::section::loaded_covert_local_path_solve ).count ==
           local_path_solves );
    CHECK( valid_histogram( samples(
                                bandit_live_world_probe::section::loaded_covert_prepass ) ) );
    CHECK( valid_histogram( samples(
                                bandit_live_world_probe::section::loaded_covert_member_motor ) ) );
    CHECK( overmap_solves <= 10 );
    CHECK( local_path_solves <= 2 );
    CHECK( site.active_outing.phase == ( scenario == 0 ?
                                         bandit_live_world::scout_phase::observing :
                                         bandit_live_world::scout_phase::burned_withdrawal ) );
    if( overmap_solves > 0 ) {
        CHECK( valid_histogram( samples(
                                    bandit_live_world_probe::section::loaded_covert_overmap_route_solve ) ) );
    }
    if( local_path_solves > 0 ) {
        CHECK( valid_histogram( samples(
                                    bandit_live_world_probe::section::loaded_covert_local_path_solve ) ) );
    }
    if( scenario == 0 ) {
        CHECK( overmap_solves == 0 );
        CHECK( local_path_solves == 0 );
        CHECK( scout.pos_abs() == scout_before_profile );
        CHECK( partner.pos_abs() == partner_before_profile );
    } else if( scenario == 1 ) {
        CHECK( overmap_solves == 10 );
        CHECK( local_path_solves == 2 );
        CHECK( scout.pos_abs() != scout_before_profile );
        CHECK( partner.pos_abs() != partner_before_profile );
    } else if( scenario == 2 ) {
        CHECK( overmap_solves == 10 );
        CHECK( local_path_solves == 1 );
        CHECK( scout.pos_abs() != scout_before_profile );
    } else {
        CHECK( overmap_solves == 0 );
        CHECK( local_path_solves == 2 );
        CHECK( scout.pos_abs() != scout_before_profile );
        CHECK( partner.pos_abs() != partner_before_profile );
    }
}

TEST_CASE( "native fear does not consume a prior approach path",
           "[npc][behavior][combat][native_flee_route_owner]" )
{
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    clear_npcs();
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &player = get_avatar();
    player.setpos( here, tripoint_bub_ms( 60, 50, 0 ) );
    arm_shooter( player, itype_M24 );
    npc &actor = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( actor, true );
    actor.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    const character_id actor_id = actor.getID();
    on_out_of_scope remove_actor( [actor_id]() {
        g->remove_npc( actor_id );
        overmap_buffer.remove_npc( actor_id );
    } );
    REQUIRE( player.pos_bub( here ) == tripoint_bub_ms( 60, 50, 0 ) );
    REQUIRE( actor.pos_bub( here ) == tripoint_bub_ms( 50, 50, 0 ) );
    actor.set_attitude( NPCATT_KILL );
    actor.set_mission( NPC_MISSION_NULL );
    actor.guard_pos.reset();
    actor.clear_ai_guard_pos();
    // This is an independently fleeing hostile, not a close-follow formation.
    actor.rules.clear_flag( ally_rule::follow_close );
    const tripoint_abs_ms ordered = actor.pos_abs() + point( 3, 0 );
    actor.goto_to_this_pos = ordered;
    REQUIRE( actor.update_path( here.get_bub( ordered ) ) );
    REQUIRE_FALSE( actor.path.empty() );
    REQUIRE( actor.path.front().x() > actor.pos_bub( here ).x() );
    REQUIRE( actor.sees( here, player ) );
    const auto before = actor.pos_abs();
    const int hp = actor.get_hp();
    actor.set_attitude( NPCATT_FLEE_TEMP );
    actor.add_effect( effect_npc_run_away, 10_turns );
    actor.regen_ai_cache();
    REQUIRE( actor.current_target() == static_cast<Creature *>( &player ) );
    REQUIRE( actor.danger_assessment() > 0.0f );
    actor.set_moves( 100 );
    actor.move();
    // An open-field escape has no obstacle requiring approach to the enemy.
    // Assert actual motion, rather than demanding a particular cache layout.
    CHECK( actor.pos_abs() != before );
    CHECK( actor.pos_abs().x() <= before.x() );
    CHECK( actor.get_moves() < 100 );
    CHECK( actor.get_hp() == hp );
    CHECK( actor.goto_to_this_pos == ordered );

    // Repeating an already active fear attitude must not reset a real newly
    // selected retreat route or mint credit. The next native action follows it.
    const auto retreat = actor.pos_abs() + point( -3, 0 );
    REQUIRE( actor.update_path( here.get_bub( retreat ) ) );
    const auto retained = actor.path;
    const int moves = actor.get_moves();
    actor.set_attitude( NPCATT_FLEE_TEMP );
    CHECK( actor.path == retained );
    CHECK( actor.get_moves() == moves );
    const auto retreat_before = actor.pos_abs();
    actor.set_moves( 100 );
    actor.move();
    CHECK( actor.pos_abs().x() < retreat_before.x() );
    CHECK( actor.get_moves() < 100 );
}

TEST_CASE( "faction_hostile_tired_npc_fights_not_sleeps", "[npc][npc_ai][needs]" )
{
    g->faction_manager_ptr->create_if_needed();
    clear_map_without_vision();
    clear_avatar();
    // 30+ minutes past turn_zero so can_sleep() cooldown does not interfere.
    calendar::turn = calendar::turn_zero + 1_hours;

    Character &player_character = get_player_character();
    npc &bandit = spawn_npc( player_character.pos_bub().xy() + point( 0, 3 ), "thug" );
    clear_character( bandit, true );
    bandit.set_hunger( 0 );
    bandit.set_thirst( 0 );
    bandit.set_stored_kcal( bandit.get_healthy_kcal() );
    bandit.set_all_parts_temp_conv( BODYTEMP_NORM );
    bandit.set_all_parts_temp_cur( BODYTEMP_NORM );
    // Exhausted -- would sleep if no danger present.
    bandit.set_sleepiness( 800 );
    bandit.set_moves( 100 );

    // Thug is guaranteed_hostile by faction, but attitude starts neutral.
    // The move() pipeline must detect the player as a threat and choose
    // combat over sleep.
    REQUIRE( bandit.guaranteed_hostile() );
    REQUIRE_FALSE( bandit.is_enemy() );

    bandit.move();

    // Must NOT have fallen asleep.
    CHECK_FALSE( bandit.has_effect( effect_sleep ) );
    CHECK_FALSE( bandit.has_effect( effect_lying_down ) );
    // The attitude must have flipped to hostile.
    CHECK( bandit.is_enemy() );
}

// ---------------------------------------------------------------------------
// Helper-level tests for local resource acquisition
// ---------------------------------------------------------------------------

TEST_CASE( "npc_find_nearby_water_sources", "[npc][needs]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "finds adjacent fresh shallow water" ) {
        here.ter_set( adj, ter_t_water_sh );
        std::vector<npc::scored_water_source> sources = guy.find_nearby_water_sources();
        REQUIRE( !sources.empty() );
        CHECK( sources[0].pos == adj );
    }

    SECTION( "ignores salt water" ) {
        here.ter_set( adj, ter_t_swater_sh );
        CHECK( guy.find_nearby_water_sources().empty() );
    }

    SECTION( "finds water within 6 tiles, returns exact position" ) {
        tripoint_bub_ms water_at = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.ter_set( water_at, ter_t_water_sh );
        std::vector<npc::scored_water_source> sources = guy.find_nearby_water_sources();
        REQUIRE( !sources.empty() );
        CHECK( sources[0].pos == water_at );
    }

    SECTION( "ignores water beyond 6 tiles" ) {
        here.ter_set( guy.pos_bub() + tripoint( 7, 0, 0 ), ter_t_water_sh );
        CHECK( guy.find_nearby_water_sources().empty() );
    }

    SECTION( "sorted by distance, closest first" ) {
        tripoint_bub_ms close = guy.pos_bub() + tripoint::east;
        tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( close, ter_t_water_sh );
        here.ter_set( distant, ter_t_water_sh );
        std::vector<npc::scored_water_source> sources = guy.find_nearby_water_sources();
        REQUIRE( sources.size() >= 2 );
        CHECK( sources[0].pos == close );
        CHECK( sources[0].dist <= sources[1].dist );
    }

    SECTION( "ignores finite water sources" ) {
        here.ter_set( adj, ter_t_water_dispenser );
        CHECK( guy.find_nearby_water_sources().empty() );
    }

    SECTION( "ignores water behind walls (no LOS)" ) {
        // Place water behind a wall -- NPC can't see it
        tripoint_bub_ms wall_pos = guy.pos_bub() + tripoint::east;
        tripoint_bub_ms water_behind = guy.pos_bub() + tripoint( 2, 0, 0 );
        here.ter_set( wall_pos, ter_t_concrete_wall );
        here.ter_set( water_behind, ter_t_water_sh );
        here.build_map_cache( 0 );
        REQUIRE_FALSE( guy.sees( here, water_behind ) );
        CHECK( guy.find_nearby_water_sources().empty() );
    }
}

TEST_CASE( "npc_drink_from_water_source", "[npc][needs]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.stomach.empty();
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    here.ter_set( adj, ter_t_water_sh );
    std::vector<npc::scored_water_source> sources = guy.find_nearby_water_sources();
    REQUIRE( !sources.empty() );
    const tripoint_bub_ms water_pos = sources[0].pos;

    SECTION( "drinking fills stomach, lowers thirst, no movement" ) {
        guy.set_thirst( 200 );
        const int thirst_before = guy.get_thirst();
        const tripoint_bub_ms pos_before = guy.pos_bub();
        const units::volume water_before = guy.stomach.get_water();
        REQUIRE( guy.drink_from_water_source( water_pos ) );
        CHECK( guy.stomach.get_water() > water_before );
        CHECK( guy.get_thirst() < thirst_before );
        CHECK( guy.pos_bub() == pos_before );
    }

    SECTION( "full stomach returns false, no water added" ) {
        const units::volume room = guy.stomach.stomach_remaining( guy );
        guy.stomach.ingest( { room, 0_ml, {} } );
        const units::volume water_before = guy.stomach.get_water();
        guy.set_thirst( 600 );
        CHECK_FALSE( guy.drink_from_water_source( water_pos ) );
        CHECK( guy.stomach.get_water() == water_before );
    }

    SECTION( "zero thirst returns false" ) {
        guy.set_thirst( 0 );
        CHECK_FALSE( guy.drink_from_water_source( water_pos ) );
    }
}

TEST_CASE( "npc_find_nearby_food", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_thirst( 100 );
    guy.set_stored_kcal( 5000 );
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    REQUIRE_FALSE( guy.is_player_ally() );

    SECTION( "finds food on adjacent tile, returns correct item" ) {
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        std::vector<npc::scored_item> food = guy.find_nearby_food();
        REQUIRE( !food.empty() );
        CHECK( food[0].score > 0.0f );
        CHECK( food[0].loc.get_item()->typeId() == itype_sandwich_cheese_grilled );
        CHECK( food[0].loc.pos_bub( here ) == adj );
    }

    SECTION( "results sorted by descending score" ) {
        // Two different foods; verify the list is sorted descending by score.
        here.add_item_or_charges( adj, item( itype_honeycomb ) );
        tripoint_bub_ms adj2 = guy.pos_bub() + point::west;
        here.add_item_or_charges( adj2, item( itype_sandwich_cheese_grilled ) );
        std::vector<npc::scored_item> food = guy.find_nearby_food();
        REQUIRE( food.size() >= 2 );
        CHECK( food[0].score >= food[1].score );
    }

    SECTION( "does not find food beyond 6 tiles" ) {
        tripoint_bub_ms distant = guy.pos_bub() + tripoint( 7, 0, 0 );
        here.add_item_or_charges( distant, item( itype_sandwich_cheese_grilled ) );
        CHECK( guy.find_nearby_food().empty() );
    }

    SECTION( "ally without allow_pick_up still finds food for consumption" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        CHECK_FALSE( guy.find_nearby_food().empty() );
    }

    SECTION( "ally skips food in NO_NPC_PICKUP zone" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        const tripoint_abs_ms abs_adj = here.get_abs( adj );
        mapgen_place_zone( abs_adj, abs_adj, zone_type_NO_NPC_PICKUP,
                           faction_your_followers, {}, "no_pickup" );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        CHECK( guy.find_nearby_food().empty() );
    }

    SECTION( "dry food found but scored lower when thirsty" ) {
        // Thirst-dominant NPCs still find dry food (no hard filter).
        // rate_food penalizes thirst-inducing items when thirsty,
        // so hydrating food naturally ranks higher.
        guy.set_thirst( 400 );
        guy.set_hunger( 50 );
        item dry_food( itype_meat_cooked );
        REQUIRE( dry_food.get_comestible() );
        REQUIRE( dry_food.get_comestible()->quench <= 0 );
        here.add_item_or_charges( adj, dry_food );
        CHECK_FALSE( guy.find_nearby_food().empty() );
    }
}

TEST_CASE( "npc_find_nearby_warm_clothing", "[npc][needs]" )
{
    clear_map_without_vision();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    here.build_map_cache( 0 );
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    REQUIRE_FALSE( guy.is_player_ally() );

    SECTION( "finds sweater on adjacent tile, correct item and warmth score" ) {
        here.add_item_or_charges( adj, item( itype_sweater ) );
        std::vector<npc::scored_item> warm = guy.find_nearby_warm_clothing();
        REQUIRE( !warm.empty() );
        CHECK( warm[0].loc.get_item()->typeId() == itype_sweater );
        CHECK( warm[0].loc.pos_bub( here ) == adj );
        CHECK( warm[0].score == static_cast<float>( item( itype_sweater ).get_warmth() ) );
    }

    SECTION( "results sorted by descending warmth" ) {
        here.add_item_or_charges( adj, item( itype_apron_leather ) );
        tripoint_bub_ms adj2 = guy.pos_bub() + point::west;
        here.add_item_or_charges( adj2, item( itype_sweater ) );
        std::vector<npc::scored_item> warm = guy.find_nearby_warm_clothing();
        REQUIRE( warm.size() >= 2 );
        CHECK( warm[0].score >= warm[1].score );
        CHECK( warm[0].loc.get_item()->typeId() == itype_sweater );
    }

    SECTION( "ally without allow_pick_up still finds clothing for wearing" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        CHECK_FALSE( guy.find_nearby_warm_clothing().empty() );
    }
}

TEST_CASE( "npc_move_to_and_verify", "[npc][needs]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    map &here = get_map();

    SECTION( "moves toward passable target, distance decreases" ) {
        tripoint_bub_ms target = guy.pos_bub() + tripoint( 3, 0, 0 );
        REQUIRE( here.passable( target ) );
        const int dist_before = rl_dist( guy.pos_bub(), target );
        REQUIRE( guy.move_to_and_verify( npc_trip_spec::legacy_nearest_passable( target, false ) ) );
        CHECK( rl_dist( guy.pos_bub(), target ) < dist_before );
    }

    SECTION( "impassable target: nearest_passable finds adjacent passable tile" ) {
        tripoint_bub_ms target = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( target, ter_t_wall_glass );
        REQUIRE( here.impassable( target ) );
        REQUIRE( here.passable( target + tripoint::west ) );
        REQUIRE( guy.move_to_and_verify( npc_trip_spec::legacy_nearest_passable( target, false ) ) );
        CHECK( guy.pos_bub() != target );
        CHECK( here.passable( guy.pos_bub() ) );
        CHECK( rl_dist( guy.pos_bub(), target ) < 3 );
    }

    SECTION( "unreachable target returns false, NPC stays" ) {
        tripoint_bub_ms target = guy.pos_bub() + tripoint( 3, 0, 0 );
        for( const tripoint_bub_ms &wall : here.points_in_radius( target, 1 ) ) {
            if( wall != target ) {
                here.ter_set( wall, ter_t_wall_glass );
            }
        }
        REQUIRE( here.impassable( target + tripoint::west ) );
        const tripoint_bub_ms before = guy.pos_bub();
        CHECK_FALSE( guy.move_to_and_verify( npc_trip_spec::legacy_nearest_passable( target, false ) ) );
        CHECK( guy.pos_bub() == before );
    }
}

TEST_CASE( "npc_ownership_blocks_ground_food", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_weather().forced_temperature = 20_C;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_thirst( 100 );
    guy.set_stored_kcal( 5000 );
    set_time_to_day();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    REQUIRE_FALSE( guy.is_player_ally() );
    // Place player close enough to see NPC and adj tile
    get_player_character().setpos( here, guy.pos_bub() + tripoint( 0, -2, 0 ) );
    REQUIRE( get_player_view().sees( here, guy.pos_bub( here ) ) );
    REQUIRE( get_player_view().sees( here, adj ) );

    SECTION( "high-trust NPC skips player-owned food (caught stealing)" ) {
        // stealing_threshold = 10 + 100/5 - 5 - 0 = 25 > 0
        // would_always_steal = false; player sees NPC -> won't steal
        guy.get_faction()->trusts_u = 100;
        guy.personality.aggression = 5;
        guy.personality.collector = 0;
        item owned_food( itype_sandwich_cheese_grilled );
        owned_food.set_owner( get_player_character() );
        here.add_item_or_charges( adj, owned_food );
        CHECK( guy.find_nearby_food().empty() );
    }

    SECTION( "aggressive NPC takes player-owned food (always steals)" ) {
        // stealing_threshold = 10 + 0/5 - 20 - 0 = -10 < 0
        // would_always_steal = true, ignores visibility
        guy.get_faction()->trusts_u = 0;
        guy.personality.aggression = 20;
        guy.personality.collector = 0;
        item owned_food( itype_sandwich_cheese_grilled );
        owned_food.set_owner( get_player_character() );
        here.add_item_or_charges( adj, owned_food );
        std::vector<npc::scored_item> food = guy.find_nearby_food();
        CHECK_FALSE( food.empty() );
    }

    faction &owner = *g->faction_manager_ptr->get( faction_debuggers );
    faction &mine = *guy.get_faction();
    REQUIRE( mine.id == faction_tacoma_commune );
    const auto owner_relations = owner.relations;
    const auto my_relations = mine.relations;
    const int owner_likes_u = owner.likes_u;
    on_out_of_scope restore_factions( [&]() {
        owner.relations = owner_relations;
        mine.relations = my_relations;
        owner.likes_u = owner_likes_u;
    } );
    const auto relate = []( faction & from, const faction & to,
    const npc_factions::relationship r ) {
        from.relations[to.id.str()].set( static_cast<size_t>( r ) );
    };
    REQUIRE_FALSE( owner.guaranteed_hostile() );
    const auto owned_by_debuggers = [&]() {
        item food( itype_sandwich_cheese_grilled );
        food.set_owner( faction_debuggers );
        return item_location( map_cursor( adj ), &here.add_item_or_charges( adj, food ) );
    };

    SECTION( "another faction's food is left alone" ) {
        owned_by_debuggers();
        CHECK( guy.find_nearby_food().empty() );
    }
    SECTION( "an owner that shares its stuff with the NPC's faction" ) {
        relate( owner, mine, npc_factions::relationship::share_my_stuff );
        owned_by_debuggers();
        CHECK_FALSE( guy.find_nearby_food().empty() );
    }
    SECTION( "NPC's faction sharing with the owner gives it no claim" ) {
        relate( mine, owner, npc_factions::relationship::share_my_stuff );
        owned_by_debuggers();
        CHECK( guy.find_nearby_food().empty() );
    }
    SECTION( "public goods are poured out, not taken whole" ) {
        relate( owner, mine, npc_factions::relationship::share_public_goods );
        const item_location food = owned_by_debuggers();
        CHECK( guy.find_nearby_food().empty() );
        CHECK_FALSE( guy.may_use_source( food, npc::take_kind::whole ) );
        CHECK( guy.may_use_source( food, npc::take_kind::drink_extract ) );
    }
    SECTION( "NPC's faction would kill the owner on sight" ) {
        relate( mine, owner, npc_factions::relationship::kill_on_sight );
        owned_by_debuggers();
        CHECK_FALSE( guy.find_nearby_food().empty() );
    }
    SECTION( "owner would kill the NPC's faction on sight" ) {
        relate( owner, mine, npc_factions::relationship::kill_on_sight );
        owned_by_debuggers();
        CHECK( guy.find_nearby_food().empty() );
    }
    SECTION( "an owner hostile to the player" ) {
        owner.likes_u = -20;
        REQUIRE( owner.guaranteed_hostile() );
        owned_by_debuggers();
        THEN( "the player's ally takes it" ) {
            guy.set_fac( faction_your_followers );
            guy.set_attitude( NPCATT_FOLLOW );
            REQUIRE( guy.is_player_ally() );
            CHECK_FALSE( guy.find_nearby_food().empty() );
        }
        THEN( "anyone else leaves it" ) {
            CHECK( guy.find_nearby_food().empty() );
        }
    }
    SECTION( "free food in an owned cart" ) {
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart, adj, 0_degrees, 0,
                                          veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        cart->set_owner( faction_debuggers );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sandwich_cheese_grilled ) );
        REQUIRE( here.i_at( adj ).empty() );
        THEN( "cart's owner keeps it" ) {
            CHECK( guy.find_nearby_food().empty() );
        }
        THEN( "an owner that shares lets it go" ) {
            relate( owner, mine, npc_factions::relationship::share_my_stuff );
            CHECK_FALSE( guy.find_nearby_food().empty() );
        }
    }
    SECTION( "free food in an owned backpack" ) {
        item pack( itype_backpack );
        REQUIRE( pack.put_in( item( itype_sandwich_cheese_grilled ),
                              pocket_type::CONTAINER ).success() );
        pack.set_owner( faction_debuggers );
        item &placed = here.add_item_or_charges( adj, pack );
        REQUIRE( placed.all_items_top().size() == 1 );
        item *sandwich = placed.all_items_top().front();
        sandwich->remove_owner();
        const item_location food( item_location( map_cursor( adj ), &placed ), sandwich );
        REQUIRE( food->get_owner().is_null() );
        THEN( "backpack's owner keeps it" ) {
            CHECK_FALSE( guy.may_take( food ) );
        }
        THEN( "an owner that shares lets it go" ) {
            relate( owner, mine, npc_factions::relationship::share_my_stuff );
            CHECK( guy.may_take( food ) );
        }
    }
    SECTION( "free food on the ground under an owned vehicle" ) {
        vehicle *veh = here.add_vehicle( vehicle_prototype_none, adj, 0_degrees, 0,
                                         veh_spawn_status::UNDAMAGED );
        REQUIRE( veh != nullptr );
        veh->install_part( here, point_rel_ms::zero, vpart_frame );
        here.rebuild_vehicle_level_caches();
        veh->set_owner( faction_debuggers );
        REQUIRE( here.veh_at( adj ) );
        REQUIRE_FALSE( here.veh_at( adj ).cargo() );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        REQUIRE_FALSE( here.i_at( adj ).empty() );
        CHECK_FALSE( guy.find_nearby_food().empty() );
    }
}

TEST_CASE( "npc_pickup_follows_the_ownership_rule", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    REQUIRE_FALSE( guy.is_player_ally() );
    // anything's worth picking up
    guy.personality.collector = 30;
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + tripoint::east;
    item &lighter = here.add_item_or_charges( adj, item( itype_lighter ) );
    here.build_map_cache( 0 );
    guy.wanted_item = item_location( map_cursor( adj ), &lighter );
    guy.wanted_item_pos = adj;
    guy.fetching_item = true;
    const auto on_ground = [&]( const itype_id & id ) {
        int n = 0;
        for( const item &it : here.i_at( adj ) ) {
            n += it.typeId() == id ? 1 : 0;
        }
        return n;
    };

    SECTION( "a free item is picked up" ) {
        guy.pick_up_item();
        CHECK( guy.has_amount( itype_lighter, 1 ) );
        CHECK( on_ground( itype_lighter ) == 0 );
    }
    SECTION( "an item claimed after it was chosen is left" ) {
        lighter.set_owner( faction_debuggers );
        guy.pick_up_item();
        CHECK_FALSE( guy.has_amount( itype_lighter, 1 ) );
        CHECK( on_ground( itype_lighter ) == 1 );
        CHECK_FALSE( guy.fetching_item );
    }
    SECTION( "an owned item beside the free one is left" ) {
        item crackers( itype_crackers );
        crackers.set_owner( faction_debuggers );
        here.add_item_or_charges( adj, crackers );
        REQUIRE( on_ground( itype_crackers ) == 1 );
        guy.pick_up_item();
        CHECK( guy.has_amount( itype_lighter, 1 ) );
        CHECK( on_ground( itype_crackers ) == 1 );
    }
    SECTION( "free item in a cart" ) {
        const tripoint_bub_ms cart_pos = guy.pos_bub() + tripoint::north;
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart, cart_pos, 0_degrees,
                                          0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( cart_pos ).cargo();
        REQUIRE( cargo.has_value() );
        const std::optional<vehicle_stack::iterator> added = cargo->vehicle().add_item( here,
                cargo->part(), item( itype_flint_steel ) );
        REQUIRE( added.has_value() );
        item &flint = **added;
        here.build_map_cache( 0 );
        guy.wanted_item = item_location( vehicle_cursor( cargo->vehicle(),
                                         static_cast<ptrdiff_t>( cargo->part_index() ) ), &flint );
        guy.wanted_item_pos = cart_pos;
        THEN( "unowned cart gives it up" ) {
            guy.pick_up_item();
            CHECK( guy.has_amount( itype_flint_steel, 1 ) );
            CHECK( cargo->items().empty() );
        }
        THEN( "cart's owner keeps it" ) {
            cart->set_owner( faction_debuggers );
            guy.pick_up_item();
            CHECK_FALSE( guy.has_amount( itype_flint_steel, 1 ) );
            CHECK( cargo->items().size() == 1 );
        }
    }
}

TEST_CASE( "npc_consume_food_at_helper", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_stored_kcal( 5000 );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "consumes ground food, item removed from map" ) {
        item &spawned = here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        const size_t count_before = here.i_at( adj ).size();
        item_location loc( map_cursor( adj ), &spawned );
        REQUIRE( guy.consume_food_at( loc ) );
        finish_meal( guy );
        CHECK( here.i_at( adj ).size() < count_before );
    }

    SECTION( "null item_location returns false" ) {
        item_location empty;
        CHECK_FALSE( guy.consume_food_at( empty ) );
    }
}

TEST_CASE( "item_sources_are_judged_alike_when_found_and_when_taken", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_stored_kcal( guy.get_healthy_kcal() / 2 );
    guy.stomach.empty();
    guy.guts.empty();
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + tripoint::east;

    SECTION( "food that NPC won't eat is not eaten when it is reached" ) {
        guy.set_mutation( trait_VEGETARIAN );
        item &meat = here.add_item_or_charges( adj, item( itype_meat_cooked ) );
        const item_location loc( map_cursor( adj ), &meat );
        REQUIRE( guy.intake_useful( npc::need_goal_id::eat_food ) );
        REQUIRE_FALSE( guy.will_eat( meat ).success() );
        REQUIRE( guy.find_nearby_food( npc::consume_filter::food_only ).empty() );
        CHECK_FALSE( guy.consume_food_at( loc ) );
        CHECK( guy.activity.id() != ACT_CONSUME );
        CHECK( here.i_at( adj ).size() == 1 );
    }
    SECTION( "food of no use now is neither found nor taken" ) {
        item &sandwich = here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        const item_location loc( map_cursor( adj ), &sandwich );
        REQUIRE_FALSE( guy.find_nearby_food().empty() );
        nutrients meal;
        meal.calories = 500 * 1000;
        guy.stomach.ingest( { 0_ml, guy.stomach.capacity( guy ) * 13 / 25, meal } );
        REQUIRE_FALSE( guy.intake_useful( npc::need_goal_id::eat_food ) );
        REQUIRE( guy.will_eat( sandwich ).success() );
        CHECK( guy.find_nearby_food().empty() );
        CHECK_FALSE( guy.consume_food_at( loc ) );
    }
    SECTION( "each source has the take kind its item implies" ) {
        item &sandwich = here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        item bottle( itype_bottle_plastic );
        REQUIRE( bottle.put_in( item( itype_water_clean, calendar::turn, 2 ),
                                pocket_type::CONTAINER ).success() );
        item &placed = here.add_item_or_charges( adj, bottle );
        const item_location bottle_loc( map_cursor( adj ), &placed );
        item *water = nullptr;
        placed.visit_items( [&water]( item * it, item * ) {
            if( it->typeId() == itype_water_clean ) {
                water = it;
                return VisitResponse::ABORT;
            }
            return VisitResponse::NEXT;
        } );
        REQUIRE( water != nullptr );
        THEN( "drink poured out of its container is extracted" ) {
            CHECK( npc::take_kind_for( item_location( bottle_loc, water ) ) ==
                   npc::take_kind::drink_extract );
        }
        THEN( "container + meal taken whole" ) {
            CHECK( npc::take_kind_for( bottle_loc ) == npc::take_kind::whole );
            CHECK( npc::take_kind_for( item_location( map_cursor( adj ), &sandwich ) ) ==
                   npc::take_kind::whole );
        }
    }
}

TEST_CASE( "npc_wear_item_at_helper", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "wears ground sweater, item removed from map" ) {
        item &spawned = here.add_item_or_charges( adj, item( itype_sweater ) );
        const size_t count_before = here.i_at( adj ).size();
        item_location loc( map_cursor( adj ), &spawned );
        REQUIRE( guy.wear_item_at( loc ) );
        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( here.i_at( adj ).size() < count_before );
    }

    SECTION( "null item_location returns false" ) {
        item_location empty;
        CHECK_FALSE( guy.wear_item_at( empty ) );
    }

    SECTION( "wears a sweater owned by another faction despite stored \"never\"" ) {
        faction &owner = *g->faction_manager_ptr->get( faction_robofac );
        restore_on_out_of_scope<std::optional<bool>> restore_owner( owner.steal_persist );
        // stored "never" refuses the player; the NPC must not be refused
        owner.steal_persist = false;
        item sweater( itype_sweater );
        sweater.set_owner( faction_robofac );
        item &spawned = here.add_item_or_charges( adj, sweater );
        REQUIRE_FALSE( spawned.is_owned_by( guy, true ) );
        CHECK( avatar_action::check_stealing( guy, spawned ) );
        item_location loc( map_cursor( adj ), &spawned );
        REQUIRE( guy.wear_item_at( loc ) );
        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( here.i_at( adj ).empty() );
        CHECK( owner.steal_persist == std::optional<bool>( false ) );
    }

    SECTION( "player refused a sweater owned by another faction" ) {
        avatar &u = get_avatar();
        u.set_value( "THIEF_MODE", "THIEF_ASK" );
        faction &owner = *g->faction_manager_ptr->get( faction_robofac );
        restore_on_out_of_scope<std::optional<bool>> restore_owner( owner.steal_persist );
        owner.steal_persist = false;
        const tripoint_bub_ms spot = u.pos_bub() + tripoint::north;
        item sweater( itype_sweater );
        sweater.set_owner( faction_robofac );
        item &spawned = here.add_item_or_charges( spot, sweater );
        REQUIRE_FALSE( spawned.is_owned_by( u, true ) );
        CHECK_FALSE( u.wear( item_location( map_cursor( spot ), &spawned ), false ).has_value() );
        CHECK_FALSE( u.is_wearing( itype_sweater ) );
        CHECK_FALSE( here.i_at( spot ).empty() );
        CHECK_FALSE( avatar_action::check_stealing( u, spawned ) );
    }
}

// follower with a broken leg wearing an arm splint, so splint is obsolete; pack adds a backpack
static npc &spawn_obsolete_splint_follower( const bool pack )
{
    clear_avatar();
    clear_map_with_vision();
    set_time_to_day();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    const tripoint_bub_ms at( 50, 50, 0 );
    get_avatar().setpos( get_map(), at + tripoint::east );
    npc &guy = spawn_npc( at.xy(), "test_talker" );
    clear_character( guy, true );
    guy.setpos( get_map(), at );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.rules.set_flag( ally_rule::follow_close );
    if( pack ) {
        guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    }
    guy.stomach.empty();
    guy.guts.empty();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    get_map().build_map_cache( 0 );
    guy.set_part_hp_cur( body_part_leg_l, 0 );
    REQUIRE( guy.is_limb_broken( body_part_leg_l ) );
    REQUIRE( guy.worn.wear_item( guy, item( itype_arm_splint ), false, false ) );
    REQUIRE( guy.is_wearing( itype_arm_splint ) );
    return guy;
}

static std::vector<const item *> splints_on_tile( const npc &guy )
{
    std::vector<const item *> ret;
    for( const item &it : get_map().i_at( guy.pos_bub() ) ) {
        if( it.typeId() == itype_arm_splint ) {
            ret.push_back( &it );
        }
    }
    return ret;
}

static std::vector<const item *> splints_carried( const npc &guy )
{
    return guy.items_with( []( const item & it ) {
        return it.typeId() == itype_arm_splint;
    } );
}

TEST_CASE( "npc_keeps_the_obsolete_splint_it_takes_off", "[npc][needs]" )
{
    const auto taken_off = []( const npc & n ) {
        return !n.is_wearing( itype_arm_splint );
    };
    GIVEN( "follower with a pack" ) {
        npc &guy = spawn_obsolete_splint_follower( true );
        REQUIRE( splints_carried( guy ).size() == 1 );
        REQUIRE( splints_on_tile( guy ).empty() );
        WHEN( "turns pass" ) {
            run_npc_turns( guy, 60, taken_off );
            THEN( "NPC carries and owns exactly one splint" ) {
                REQUIRE_FALSE( guy.is_wearing( itype_arm_splint ) );
                const std::vector<const item *> carried = splints_carried( guy );
                REQUIRE( carried.size() == 1 );
                CHECK( carried.front()->is_owned_by( guy ) );
                CHECK( splints_on_tile( guy ).empty() );
            }
        }
    }
    GIVEN( "follower with no pack and empty hands" ) {
        npc &guy = spawn_obsolete_splint_follower( false );
        REQUIRE_FALSE( guy.is_armed() );
        REQUIRE( splints_carried( guy ).size() == 1 );
        REQUIRE( splints_on_tile( guy ).empty() );
        WHEN( "turns pass" ) {
            run_npc_turns( guy, 60, taken_off );
            THEN( "exactly one splint lies on the NPC's tile, owned by the NPC" ) {
                REQUIRE_FALSE( guy.is_wearing( itype_arm_splint ) );
                CHECK( splints_carried( guy ).empty() );
                const std::vector<const item *> dropped = splints_on_tile( guy );
                REQUIRE( dropped.size() == 1 );
                CHECK( dropped.front()->is_owned_by( guy ) );
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Integration tests: address_needs with ground resources
// ---------------------------------------------------------------------------

TEST_CASE( "npc_address_needs_ground_water", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.stomach.empty();
    guy.guts.empty();
    REQUIRE_FALSE( guy.is_player_ally() );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "extreme thirst: adjacent water consumed before danger gate" ) {
        guy.set_thirst( 200 );
        REQUIRE( guy.get_thirst() > 80 );
        here.ter_set( adj, ter_t_water_sh );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.stomach.get_water() > 0_ml );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent water: blocked by danger gate" ) {
        guy.set_thirst( 200 );
        tripoint_bub_ms water_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( water_at, ter_t_water_sh );
        REQUIRE( square_dist( guy.pos_bub(), water_at ) > 1 );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.stomach.get_water() == 0_ml );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent water: NPC paths toward it (extreme thirst, low danger)" ) {
        guy.set_thirst( 200 );
        REQUIRE( guy.get_thirst() > 80 );
        tripoint_bub_ms water_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( water_at, ter_t_water_sh );
        const int dist_before = rl_dist( guy.pos_bub(), water_at );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), water_at ) < dist_before );
    }

    SECTION( "blocked nearest water skipped, reachable farther water reached" ) {
        guy.set_thirst( 200 );
        REQUIRE( guy.get_thirst() > 80 );
        // Nearest water behind glass walls (unreachable)
        tripoint_bub_ms blocked_at = guy.pos_bub() + tripoint( 2, 0, 0 );
        for( const tripoint_bub_ms &w : here.points_in_radius( blocked_at, 1 ) ) {
            if( w != blocked_at ) {
                here.ter_set( w, ter_t_wall_glass );
            }
        }
        here.ter_set( blocked_at, ter_t_water_sh );
        // Farther water on open ground (reachable)
        tripoint_bub_ms open_at = guy.pos_bub() + tripoint( 0, 3, 0 );
        here.ter_set( open_at, ter_t_water_sh );
        REQUIRE( here.passable( open_at ) );
        const int dist_to_open = rl_dist( guy.pos_bub(), open_at );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), open_at ) < dist_to_open );
    }
}

TEST_CASE( "npc_address_needs_ground_food", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.stomach.empty();
    guy.guts.empty();
    REQUIRE_FALSE( guy.is_player_ally() );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "extreme hunger: adjacent food consumed before danger gate" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        const size_t items_before = here.i_at( adj ).size();
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );
        finish_meal( guy );

        CHECK( here.i_at( adj ).size() < items_before );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent food: blocked by danger gate" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        tripoint_bub_ms food_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( food_at, item( itype_sandwich_cheese_grilled ) );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent food: NPC paths at low danger (extreme hunger)" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        REQUIRE( guy.get_stored_kcal() + guy.stomach.get_calories() <
                 guy.get_healthy_kcal() * 0.75 );
        tripoint_bub_ms food_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( food_at, item( itype_sandwich_cheese_grilled ) );
        const int dist_before = rl_dist( guy.pos_bub(), food_at );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), food_at ) < dist_before );
    }

    SECTION( "unreachable food: NPC does not stall" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        tripoint_bub_ms food_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        for( const tripoint_bub_ms &w : here.points_in_radius( food_at, 1 ) ) {
            if( w != food_at ) {
                here.ter_set( w, ter_t_wall_glass );
            }
        }
        here.add_item_or_charges( food_at, item( itype_sandwich_cheese_grilled ) );
        REQUIRE( here.sees_some_items( food_at, guy ) );
        REQUIRE( guy.sees( here, food_at ) );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == before );
    }

    SECTION( "blocked best candidate skipped, reachable second candidate reached" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        // High-value food behind glass (unreachable)
        tripoint_bub_ms blocked_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        for( const tripoint_bub_ms &w : here.points_in_radius( blocked_at, 1 ) ) {
            if( w != blocked_at ) {
                here.ter_set( w, ter_t_wall_glass );
            }
        }
        here.add_item_or_charges( blocked_at, item( itype_sandwich_cheese_grilled ) );
        REQUIRE( here.sees_some_items( blocked_at, guy ) );
        REQUIRE( guy.sees( here, blocked_at ) );
        // Low-value food on open ground (reachable)
        tripoint_bub_ms open_at = guy.pos_bub() + tripoint( 0, 3, 0 );
        REQUIRE( here.passable( open_at ) );
        here.add_item_or_charges( open_at, item( itype_honeycomb ) );
        const int dist_to_open = rl_dist( guy.pos_bub(), open_at );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), open_at ) < dist_to_open );
    }
}

TEST_CASE( "npc_address_needs_ground_clothing", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.stomach.empty();
    guy.guts.empty();
    REQUIRE_FALSE( guy.is_player_ally() );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "freezing NPC wears adjacent sweater from ground" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.worn.wear_item( guy, item( itype_backpack ), false, false );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "adjacent sweater worn even during combat, no movement" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.worn.wear_item( guy, item( itype_backpack ), false, false );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent sweater: blocked by danger gate" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        tripoint_bub_ms sweater_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( sweater_at, item( itype_sweater ) );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK_FALSE( guy.is_wearing( itype_sweater ) );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "non-adjacent sweater: NPC paths at low danger, distance decreases" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        tripoint_bub_ms sweater_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( sweater_at, item( itype_sweater ) );
        const int dist_before = rl_dist( guy.pos_bub(), sweater_at );
        REQUIRE( dist_before > 1 );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), sweater_at ) < dist_before );
        CHECK_FALSE( guy.is_wearing( itype_sweater ) );
    }

    SECTION( "prefers inventory over ground" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.worn.wear_item( guy, item( itype_backpack ), false, false );
        guy.i_add( item( itype_sweater ) );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        const size_t ground_before = here.i_at( adj ).size();

        guy.address_needs( 0 );

        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( here.i_at( adj ).size() == ground_before );
    }
}

// === Stabilization fixes: thirst-dominant filter, quench floor, shelter, cargo, foraging ===

TEST_CASE( "npc_thirst_dominant_filter_fallback", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "dry food found when only dry food available and thirst dominant" ) {
        guy.set_thirst( 400 );
        guy.set_hunger( 50 );
        guy.set_stored_kcal( 5000 );
        item dry( itype_crackers );
        REQUIRE( dry.get_comestible() );
        REQUIRE( dry.get_comestible()->quench <= 0 );
        here.add_item_or_charges( adj, dry );

        auto food = guy.find_nearby_food();

        CHECK_FALSE( food.empty() );
        if( !food.empty() ) {
            CHECK( food[0].loc.get_item()->typeId() == itype_crackers );
        }
    }

    SECTION( "hydrating food ranked above dry when both available" ) {
        guy.set_thirst( 400 );
        guy.set_hunger( 50 );
        guy.set_stored_kcal( 5000 );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        const tripoint_bub_ms west = guy.pos_bub() + point::west;
        here.add_item_or_charges( west, item( itype_crackers ) );

        auto food = guy.find_nearby_food();

        REQUIRE( food.size() >= 2 );
        CHECK( food[0].loc.get_item()->typeId() == itype_sandwich_cheese_grilled );
        // Dry food present as lower-priority fallback
        bool has_dry = std::any_of( food.begin(), food.end(),
        []( const npc::scored_item & si ) {
            return si.loc.get_item()->typeId() == itype_crackers;
        } );
        CHECK( has_dry );
    }
}

TEST_CASE( "npc_rate_food_quench_surplus_floor", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "calorie-positive hydrating food not killed by quench penalty" ) {
        // NPC is not thirsty. Quench surplus penalty would normally make
        // weight negative for fresh hydrating food (penalty = (1-rot)*quench).
        // The floor keeps calorie-positive food available as a last resort.
        guy.set_thirst( 0 );
        guy.set_hunger( 300 );
        guy.set_stored_kcal( 5000 );
        item fruit( itype_orange );
        REQUIRE( fruit.get_comestible() );
        REQUIRE( fruit.get_comestible()->get_default_nutr() > 0 );
        REQUIRE( fruit.get_comestible()->quench > 0 );
        here.add_item_or_charges( adj, fruit );

        auto food = guy.find_nearby_food();

        REQUIRE_FALSE( food.empty() );
        CHECK( food[0].loc.get_item()->typeId() == itype_orange );
    }

    SECTION( "zero-calorie drink still rejected by quench surplus" ) {
        // The floor only applies to nutr > 0. A zero-calorie drink like
        // clean water should still be filtered out when NPC isn't thirsty.
        guy.set_thirst( 0 );
        guy.set_hunger( 300 );
        guy.set_stored_kcal( 5000 );
        item water( itype_water_clean );
        REQUIRE( water.get_comestible() );
        REQUIRE( water.get_comestible()->get_default_nutr() <= 0 );
        REQUIRE( water.get_comestible()->quench > 0 );
        here.add_item_or_charges( adj, water );

        auto food = guy.find_nearby_food();

        CHECK( food.empty() );
    }
}

TEST_CASE( "npc_find_nearby_shelters", "[npc][needs]" )
{
    clear_map_without_vision();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "finds adjacent indoor tile" ) {
        here.ter_set( adj, ter_t_floor );
        here.build_map_cache( 0 );
        auto shelters = guy.find_nearby_shelters();
        REQUIRE_FALSE( shelters.empty() );
        CHECK( shelters[0].pos == adj );
    }

    SECTION( "finds indoor tile at distance 4" ) {
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );
        auto shelters = guy.find_nearby_shelters();
        REQUIRE_FALSE( shelters.empty() );
        CHECK( shelters[0].pos == distant );
    }

    SECTION( "ignores indoor tile beyond 6" ) {
        const tripoint_bub_ms too_far = guy.pos_bub() + tripoint( 7, 0, 0 );
        here.ter_set( too_far, ter_t_floor );
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_shelters().empty() );
    }

    SECTION( "returns closest first when multiple" ) {
        const tripoint_bub_ms close = guy.pos_bub() + point::east;
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.ter_set( close, ter_t_floor );
        here.build_map_cache( 0 );
        auto shelters = guy.find_nearby_shelters();
        REQUIRE( shelters.size() >= 2 );
        CHECK( shelters[0].dist <= shelters[1].dist );
    }

    SECTION( "ignores impassable indoor tile (pony wall)" ) {
        here.ter_set( adj, ter_t_ponywall );
        here.build_map_cache( 0 );
        REQUIRE( here.has_flag( ter_furn_flag::TFLAG_INDOORS, adj ) );
        REQUIRE( here.impassable( adj ) );
        CHECK( guy.find_nearby_shelters().empty() );
    }

    SECTION( "already indoors returns empty" ) {
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_shelters().empty() );
    }

    SECTION( "ignores indoor tile occupied by creature" ) {
        here.ter_set( adj, ter_t_floor );
        here.build_map_cache( 0 );
        spawn_test_monster( "mon_zombie", adj );
        CHECK( guy.find_nearby_shelters().empty() );
    }

    SECTION( "no LOS: indoor tile behind opaque wall not found" ) {
        here.ter_set( adj, ter_t_wall );
        const tripoint_bub_ms behind = adj + point::east;
        here.ter_set( behind, ter_t_floor );
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_shelters().empty() );
    }
}

TEST_CASE( "npc_shelter_pathfinding", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();

    SECTION( "NPC paths toward indoor tile 4 away at low danger" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        const tripoint_bub_ms shelter = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( shelter, ter_t_floor );
        here.build_map_cache( 0 );
        const int dist_before = rl_dist( guy.pos_bub(), shelter );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), shelter ) < dist_before );
    }

    SECTION( "shelter at 4 blocked by danger gate" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        const tripoint_bub_ms shelter = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( shelter, ter_t_floor );
        here.build_map_cache( 0 );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK( guy.pos_bub() == before );
    }

    SECTION( "unreachable shelter: NPC stays put" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        // Shelter inside 2-tile-thick glass enclosure. Single-tile walls
        // have diagonal gaps that A* can exploit; double-thick seals them.
        const tripoint_bub_ms shelter = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( shelter, ter_t_floor );
        for( int r = 1; r <= 2; ++r ) {
            for( const tripoint_bub_ms &w : here.points_in_radius( shelter, r ) ) {
                if( w != shelter && !here.has_flag( ter_furn_flag::TFLAG_INDOORS, w ) ) {
                    here.ter_set( w, ter_t_wall_glass );
                }
            }
        }
        here.build_map_cache( 0 );
        REQUIRE( guy.sees( here, shelter ) );
        const tripoint_bub_ms before = guy.pos_bub();

        CHECK_FALSE( guy.take_shelter_nearby() );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "unreachable nearest shelter, falls through to reachable second" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        // Nearest shelter in double-thick glass enclosure (unreachable).
        const tripoint_bub_ms close = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( close, ter_t_floor );
        for( int r = 1; r <= 2; ++r ) {
            for( const tripoint_bub_ms &w : here.points_in_radius( close, r ) ) {
                if( w != close && !here.has_flag( ter_furn_flag::TFLAG_INDOORS, w ) ) {
                    here.ter_set( w, ter_t_wall_glass );
                }
            }
        }
        // Second shelter reachable (open), opposite direction.
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( -3, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );
        const int dist_to_far = rl_dist( guy.pos_bub(), distant );

        CHECK( guy.take_shelter_nearby() );
        CHECK( rl_dist( guy.pos_bub(), distant ) < dist_to_far );
    }

    SECTION( "occupied nearest shelter skipped, next candidate used" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        const tripoint_bub_ms close = guy.pos_bub() + point::east;
        here.ter_set( close, ter_t_floor );
        spawn_test_monster( "mon_zombie", close );
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 0, 3, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );
        const int dist_to_far = rl_dist( guy.pos_bub(), distant );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), distant ) < dist_to_far );
    }
}

TEST_CASE( "npc_find_food_vehicle_cargo", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    guy.set_hunger( 300 );
    guy.set_stored_kcal( 5000 );

    SECTION( "finds food in cargo-only tile (no ground items)" ) {
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart,
                                          adj, 0_degrees, 0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sandwich_cheese_grilled ) );
        REQUIRE( here.i_at( adj ).empty() );

        auto food = guy.find_nearby_food();

        REQUIRE_FALSE( food.empty() );
        CHECK( food[0].loc.get_item()->typeId() == itype_sandwich_cheese_grilled );
    }

    SECTION( "adjacent cargo food consumed via address_needs (end-to-end)" ) {
        guy.set_stored_kcal( 2000 );
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart,
                                          adj, 0_degrees, 0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sandwich_cheese_grilled ) );
        REQUIRE( here.i_at( adj ).empty() );
        const size_t cargo_before = cargo->items().size();
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );
        finish_meal( guy );

        CHECK( cargo->items().size() < cargo_before );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "cargo-locking blocks food discovery" ) {
        // Build from empty prototype: frame + trunk_floor (LOCKABLE_CARGO) + cargo_lock.
        vehicle *veh = here.add_vehicle( vehicle_prototype_none, adj, 0_degrees, 0,
                                         veh_spawn_status::UNDAMAGED );
        REQUIRE( veh != nullptr );
        const point_rel_ms origin( 0, 0 );
        veh->install_part( here, origin, vpart_frame );
        const int trunk_idx = veh->install_part( here, origin, vpart_trunk_floor );
        REQUIRE( trunk_idx >= 0 );
        const int lock_idx = veh->install_part( here, origin, vpart_cargo_lock );
        REQUIRE( lock_idx >= 0 );
        // Refresh vehicle caches after installing parts on empty prototype.
        here.rebuild_vehicle_level_caches();
        const tripoint_bub_ms cargo_pos = veh->bub_part_pos( here, trunk_idx );
        const std::optional<vpart_reference> cargo = here.veh_at( cargo_pos ).cargo();
        REQUIRE( cargo.has_value() );
        REQUIRE( here.veh_at( cargo_pos ).part_with_feature( "CARGO_LOCKING", true ).has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sandwich_cheese_grilled ) );

        CHECK( guy.find_nearby_food().empty() );
    }
}

TEST_CASE( "npc_find_clothing_vehicle_cargo", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "finds warm clothing in cargo-only tile" ) {
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart,
                                          adj, 0_degrees, 0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sweater ) );
        REQUIRE( here.i_at( adj ).empty() );

        auto warm = guy.find_nearby_warm_clothing();

        REQUIRE_FALSE( warm.empty() );
        CHECK( warm[0].loc.get_item()->typeId() == itype_sweater );
    }

    SECTION( "adjacent cargo sweater worn via address_needs (end-to-end)" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart,
                                          adj, 0_degrees, 0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sweater ) );

        guy.address_needs( 0 );

        CHECK( guy.is_wearing( itype_sweater ) );
    }

    SECTION( "cargo-locking blocks clothing discovery" ) {
        vehicle *veh = here.add_vehicle( vehicle_prototype_none, adj, 0_degrees, 0,
                                         veh_spawn_status::UNDAMAGED );
        REQUIRE( veh != nullptr );
        const point_rel_ms origin( 0, 0 );
        veh->install_part( here, origin, vpart_frame );
        const int trunk_idx = veh->install_part( here, origin, vpart_trunk_floor );
        REQUIRE( trunk_idx >= 0 );
        veh->install_part( here, origin, vpart_cargo_lock );
        here.rebuild_vehicle_level_caches();
        const tripoint_bub_ms cargo_pos = veh->bub_part_pos( here, trunk_idx );
        const std::optional<vpart_reference> cargo = here.veh_at( cargo_pos ).cargo();
        REQUIRE( cargo.has_value() );
        REQUIRE( here.veh_at( cargo_pos ).part_with_feature( "CARGO_LOCKING", true ).has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sweater ) );

        CHECK( guy.find_nearby_warm_clothing().empty() );
    }
}

TEST_CASE( "npc_find_nearby_harvestable", "[npc][needs]" )
{
    clear_map_without_vision();
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "finds adjacent forageable underbrush" ) {
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        // Underbrush uses examine_action, not the harvest system.
        // find_nearby_harvestable detects both.
        auto h = guy.find_nearby_harvestable();
        REQUIRE_FALSE( h.empty() );
        CHECK( h[0].pos == adj );
    }

    SECTION( "finds forageable terrain at distance 4" ) {
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( distant, ter_t_underbrush );
        here.build_map_cache( 0 );
        auto h = guy.find_nearby_harvestable();
        REQUIRE_FALSE( h.empty() );
        CHECK( h[0].pos == distant );
    }

    SECTION( "ignores non-harvestable terrain" ) {
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_harvestable().empty() );
    }

    SECTION( "ignores forageable terrain beyond 6" ) {
        here.ter_set( guy.pos_bub() + tripoint( 7, 0, 0 ), ter_t_underbrush );
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_harvestable().empty() );
    }

    SECTION( "returns closest first" ) {
        here.ter_set( guy.pos_bub() + tripoint( 4, 0, 0 ), ter_t_underbrush );
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        auto h = guy.find_nearby_harvestable();
        REQUIRE( h.size() >= 2 );
        CHECK( h[0].dist <= h[1].dist );
    }

    SECTION( "requires LOS" ) {
        here.ter_set( adj, ter_t_wall );
        here.ter_set( adj + point::east, ter_t_underbrush );
        here.build_map_cache( 0 );
        CHECK( guy.find_nearby_harvestable().empty() );
    }
}

// Harvest scavenging is a last-resort fallback, not reliable food production.
// is_harvestable() matches any non-empty harvest (underbrush, berry bushes,
// fruit trees, but also trees that yield sticks/leaves). Actual food output
// is seasonal RNG. Tests verify attempt-and-plumbing, not hunger relief.
TEST_CASE( "npc_harvest_scavenging", "[npc][needs]" )
{
    clear_map_without_vision();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    SECTION( "starving NPC adjacent to underbrush starts forage activity" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        REQUIRE_FALSE( guy.find_nearby_harvestable().empty() );
        REQUIRE( guy.find_nearby_food().empty() );

        guy.address_needs( 0 );

        REQUIRE( guy.activity );
        CHECK( guy.activity.id() == ACT_FORAGE );
        CHECK( guy.activity.placement == here.get_abs( adj ) );
    }

    // NOTE: Normal-hunger path also wires scavenging as fallback (after the
    // one_in(3) gate in address_needs), but that gate is non-deterministic.
    // No test for normal-path scavenging until we have a clean deterministic
    // seam. Extreme-hunger path is deterministic and fully covered here.

    SECTION( "NPC paths toward distant harvestable when starving" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        const tripoint_bub_ms bush = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bush, ter_t_underbrush );
        here.build_map_cache( 0 );
        const int dist_before = rl_dist( guy.pos_bub(), bush );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), bush ) < dist_before );
    }

    SECTION( "scavenging blocked by danger gate" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( NPC_DANGER_VERY_LOW + 1 );

        CHECK_FALSE( guy.has_activity() );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "ground food preferred over scavenging" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        const tripoint_bub_ms west = guy.pos_bub() + point::west;
        here.ter_set( west, ter_t_underbrush );
        here.build_map_cache( 0 );
        const size_t items_before = here.i_at( adj ).size();

        guy.address_needs( 0 );
        // adjacent food starts a meal, not a harvest
        finish_meal( guy );

        CHECK( here.i_at( adj ).size() < items_before );
    }

    SECTION( "distant reachable food preferred over nearby harvestable" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        const tripoint_bub_ms food_at = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.add_item_or_charges( food_at, item( itype_sandwich_cheese_grilled ) );
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        const int dist_to_food = rl_dist( guy.pos_bub(), food_at );

        guy.address_needs( 0 );

        CHECK( rl_dist( guy.pos_bub(), food_at ) < dist_to_food );
        CHECK_FALSE( guy.has_activity() );
    }

    SECTION( "cargo food preferred over scavenging" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_thirst( 0 );
        vehicle *cart = here.add_vehicle( vehicle_prototype_test_shopping_cart,
                                          adj, 0_degrees, 0, veh_spawn_status::UNDAMAGED );
        REQUIRE( cart != nullptr );
        const std::optional<vpart_reference> cargo = here.veh_at( adj ).cargo();
        REQUIRE( cargo.has_value() );
        cargo->vehicle().add_item( here, cargo->part(), item( itype_sandwich_cheese_grilled ) );
        const size_t cargo_before = cargo->items().size();
        const tripoint_bub_ms west = guy.pos_bub() + point::west;
        here.ter_set( west, ter_t_underbrush );
        here.build_map_cache( 0 );

        guy.address_needs( 0 );
        // adjacent food starts a meal, not a harvest
        finish_meal( guy );

        CHECK( cargo->items().size() < cargo_before );
    }

    // Forage activity completion (terrain transform, item spawn) belongs in the
    // activity test seam, not the NPC needs suite. The NPC activity-resume
    // backlog triggers ACT_NULL when driving do_turn() directly in tests.
    // Completion coverage for forage_activity_actor should go in
    // player_activities_test.cpp or harvest_test.cpp.
}

// Helper: place double-thick glass enclosure around a point (seals diagonal gaps)
static void enclose_in_glass( map &here, const tripoint_bub_ms &center )
{
    for( int r = 1; r <= 2; ++r ) {
        for( const tripoint_bub_ms &w : here.points_in_radius( center, r ) ) {
            if( w != center ) {
                here.ter_set( w, ter_t_wall_glass );
            }
        }
    }
}

// Helper: set up a sleepy non-ally NPC ready to call move().
// Mirrors npc_nonally_sleeps_when_tired setup.
static void make_npc_sleepy( npc &guy )
{
    guy.set_sleepiness( 800 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.set_mission( NPC_MISSION_SHELTER );
    guy.set_moves( 100 );
}

TEST_CASE( "npc_sleep_spot_reachability", "[npc][needs]" )
{
    clear_map_without_vision();
    calendar::turn = calendar::turn_zero + 1_hours;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    REQUIRE_FALSE( guy.is_player_ally() );
    map &here = get_map();

    SECTION( "reachable worse bed beats unreachable better bed" ) {
        // Good bed behind glass walls (unreachable without bashing)
        const tripoint_bub_ms walled_bed = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.ter_set( walled_bed, ter_t_floor );
        here.furn_set( walled_bed, furn_f_bed );
        enclose_in_glass( here, walled_bed );
        // Worse bed on open ground (reachable)
        const tripoint_bub_ms open_bed = guy.pos_bub() + tripoint( 0, 3, 0 );
        here.ter_set( open_bed, ter_t_floor );
        here.furn_set( open_bed, furn_f_makeshift_bed );

        const int dist_walled_before = rl_dist( guy.pos_bub(), walled_bed );
        const int dist_open_before = rl_dist( guy.pos_bub(), open_bed );

        make_npc_sleepy( guy );
        guy.move();

        CHECK( rl_dist( guy.pos_bub(), open_bed ) < dist_open_before );
        CHECK( rl_dist( guy.pos_bub(), walled_bed ) >= dist_walled_before );
    }

    SECTION( "bed behind closed door is reachable" ) {
        const tripoint_bub_ms door = guy.pos_bub() + tripoint( 2, 0, 0 );
        here.ter_set( door, ter_t_door_c );
        const tripoint_bub_ms bed = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bed, ter_t_floor );
        here.furn_set( bed, furn_f_bed );

        const int dist_before = rl_dist( guy.pos_bub(), bed );

        make_npc_sleepy( guy );
        guy.move();

        CHECK( rl_dist( guy.pos_bub(), bed ) < dist_before );
    }

    SECTION( "bed behind bashable furniture is unreachable" ) {
        // Seal bed behind double-thick locker enclosure (same pattern as glass
        // wall tests -- single thickness has diagonal gaps A* can exploit).
        const tripoint_bub_ms blocked_bed = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.ter_set( blocked_bed, ter_t_floor );
        here.furn_set( blocked_bed, furn_f_bed );
        for( int r = 1; r <= 2; ++r ) {
            for( const tripoint_bub_ms &w : here.points_in_radius( blocked_bed, r ) ) {
                if( w != blocked_bed ) {
                    here.furn_set( w, furn_f_locker );
                }
            }
        }
        // Alternative on open ground
        const tripoint_bub_ms open_bed = guy.pos_bub() + tripoint( 0, 3, 0 );
        here.ter_set( open_bed, ter_t_floor );
        here.furn_set( open_bed, furn_f_makeshift_bed );

        const int dist_blocked_before = rl_dist( guy.pos_bub(), blocked_bed );
        const int dist_open_before = rl_dist( guy.pos_bub(), open_bed );

        make_npc_sleepy( guy );
        guy.move();

        CHECK( rl_dist( guy.pos_bub(), open_bed ) < dist_open_before );
        CHECK( rl_dist( guy.pos_bub(), blocked_bed ) >= dist_blocked_before );
    }

    SECTION( "no reachable bed: NPC sleeps in place" ) {
        const tripoint_bub_ms walled_bed = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.ter_set( walled_bed, ter_t_floor );
        here.furn_set( walled_bed, furn_f_bed );
        enclose_in_glass( here, walled_bed );

        const tripoint_bub_ms before = guy.pos_bub();

        make_npc_sleepy( guy );
        guy.move();

        CHECK( guy.pos_bub() == before );
        CHECK( ( guy.has_effect( effect_sleep ) || guy.has_effect( effect_lying_down ) ) );
    }
}

TEST_CASE( "npc_no_go_zone_blocks_needs", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    calendar::turn = calendar::turn_zero + 1_hours;
    get_weather().forced_temperature = 20_C;
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.stomach.empty();
    guy.guts.empty();
    REQUIRE_FALSE( guy.is_player_ally() );
    map &here = get_map();

    // NPC_NO_GO zone covering tiles east of NPC (x >= npc_x + 1)
    const tripoint_abs_ms zone_start = guy.pos_abs() + tripoint( 1, -10, 0 );
    const tripoint_abs_ms zone_end = guy.pos_abs() + tripoint( 20, 10, 0 );
    zone_manager &mgr = zone_manager::get_manager();
    mgr.add( "test_no_go", zone_type_NPC_NO_GO, guy.get_fac_id(),
             false, true, zone_start, zone_end );
    mgr.cache_data();

    SECTION( "sleep: best bed in NPC_NO_GO is skipped" ) {
        // Good bed in no-go zone
        const tripoint_bub_ms zoned_bed = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( zoned_bed, ter_t_floor );
        here.furn_set( zoned_bed, furn_f_bed );
        // Worse bed outside zone (west)
        const tripoint_bub_ms open_bed = guy.pos_bub() + tripoint( 0, -3, 0 );
        here.ter_set( open_bed, ter_t_floor );
        here.furn_set( open_bed, furn_f_makeshift_bed );

        const int dist_zoned_before = rl_dist( guy.pos_bub(), zoned_bed );
        const int dist_open_before = rl_dist( guy.pos_bub(), open_bed );

        make_npc_sleepy( guy );
        guy.move();

        CHECK( rl_dist( guy.pos_bub(), open_bed ) < dist_open_before );
        CHECK( rl_dist( guy.pos_bub(), zoned_bed ) >= dist_zoned_before );
    }

    SECTION( "food: adjacent ground food in NPC_NO_GO not consumed" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        const tripoint_bub_ms food_at = guy.pos_bub() + point::east;
        here.add_item_or_charges( food_at, item( itype_sandwich_cheese_grilled ) );
        const size_t items_before = here.i_at( food_at ).size();
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( here.i_at( food_at ).size() == items_before );
        CHECK( guy.pos_bub() == before );
    }

    SECTION( "water: adjacent water in NPC_NO_GO not used" ) {
        guy.set_thirst( 200 );
        REQUIRE( guy.get_thirst() > 80 );
        const tripoint_bub_ms water_at = guy.pos_bub() + point::east;
        here.ter_set( water_at, ter_t_water_sh );

        guy.address_needs( 0 );

        CHECK( guy.stomach.get_water() == 0_ml );
    }

    SECTION( "shelter: indoor tile in NPC_NO_GO skipped" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        const tripoint_bub_ms shelter = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( shelter, ter_t_floor );
        here.build_map_cache( 0 );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == before );
    }

    SECTION( "harvest: harvestable in NPC_NO_GO skipped" ) {
        guy.set_stored_kcal( 2000 );
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        const tripoint_bub_ms harvest_at = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( harvest_at, ter_t_underbrush );
        here.build_map_cache( 0 );
        const tripoint_bub_ms before = guy.pos_bub();

        guy.address_needs( 0 );

        CHECK( guy.pos_bub() == before );
    }

    SECTION( "clothing: warm clothing in NPC_NO_GO not picked up" ) {
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        const tripoint_bub_ms cloth_at = guy.pos_bub() + point::east;
        here.add_item_or_charges( cloth_at, item( itype_sweater ) );
        const size_t items_before = here.i_at( cloth_at ).size();

        guy.address_needs( 0 );

        CHECK( here.i_at( cloth_at ).size() == items_before );
    }

    // Cleanup: remove test zone so it doesn't leak into other tests
    mgr.clear();
    mgr.cache_data();
}

TEST_CASE( "npc_is_no_go_position", "[npc][needs]" )
{
    clear_map_without_vision();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );

    const tripoint_abs_ms inside = guy.pos_abs() + tripoint( 3, 0, 0 );
    const tripoint_abs_ms outside = guy.pos_abs() + tripoint( -3, 0, 0 );

    zone_manager &mgr = zone_manager::get_manager();
    mgr.add( "test_no_go", zone_type_NPC_NO_GO, guy.get_fac_id(),
             false, true,
             guy.pos_abs() + tripoint( 1, -5, 0 ),
             guy.pos_abs() + tripoint( 10, 5, 0 ) );
    mgr.cache_data();

    SECTION( "true for matching faction zone" ) {
        CHECK( guy.is_no_go_position( inside ) );
    }

    SECTION( "false outside zone" ) {
        CHECK_FALSE( guy.is_no_go_position( outside ) );
    }

    SECTION( "false for different faction" ) {
        // Zone is for guy's faction; a different NPC with different faction
        // should not be blocked
        npc &other = spawn_npc( { 55, 50 }, "test_talker" );
        clear_character( other, true );
        // Set a different faction
        other.set_fac( faction_your_followers );
        REQUIRE( other.get_fac_id() != guy.get_fac_id() );
        CHECK_FALSE( other.is_no_go_position( inside ) );
    }

    mgr.clear();
    mgr.cache_data();
}

TEST_CASE( "npc_persistent_guard_pos_authority", "[npc][needs]" )
{
    clear_map_without_vision();
    calendar::turn = calendar::turn_zero + 1_hours;
    map &here = get_map();

    SECTION( "RETURN_TO_START_POS sets persistent guard_pos on first spawn" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        REQUIRE( guy.has_trait( trait_RETURN_TO_START_POS ) );

        guy.regen_ai_cache();

        CHECK( guy.guard_pos.has_value() );
        CHECK( *guy.guard_pos == guy.pos_abs() );
    }

    SECTION( "cache loss re-fills from persistent, not current position" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );

        guy.regen_ai_cache();
        const tripoint_abs_ms original_post = guy.pos_abs();
        REQUIRE( guy.guard_pos == original_post );

        // Move NPC away from post
        guy.setpos( here, guy.pos_bub() + tripoint( 5, 0, 0 ) );
        REQUIRE( guy.pos_abs() != original_post );

        // Simulate cache loss
        guy.clear_ai_guard_pos();
        REQUIRE_FALSE( guy.get_ai_guard_pos().has_value() );

        guy.regen_ai_cache();

        CHECK( guy.get_ai_guard_pos().has_value() );
        CHECK( *guy.get_ai_guard_pos() == original_post );
    }

    SECTION( "set_guard_pos writes both persistent and cache" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        const tripoint_abs_ms duty_post = guy.pos_abs() + tripoint( 10, 0, 0 );

        guy.set_guard_pos( duty_post );

        CHECK( guy.guard_pos == duty_post );
        CHECK( guy.get_ai_guard_pos() == duty_post );

        // Simulate cache loss and rebuild
        guy.clear_ai_guard_pos();
        guy.regen_ai_cache();

        CHECK( guy.get_ai_guard_pos() == duty_post );
    }

    SECTION( "sound anchor temporarily overrides cache, persistent survives" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        const tripoint_abs_ms permanent_post = guy.pos_abs();
        guy.guard_pos = permanent_post;
        guy.regen_ai_cache();
        REQUIRE( guy.get_ai_guard_pos() == permanent_post );

        // Sound investigation writes a temporary anchor to ai_cache
        // without touching persistent guard_pos.
        const tripoint_abs_ms sound_anchor = guy.pos_abs() + tripoint( 10, 0, 0 );
        guy.set_ai_guard_pos( sound_anchor );
        CHECK( guy.get_ai_guard_pos() == sound_anchor );
        CHECK( guy.guard_pos == permanent_post );

        // NPC reaches sound source; cache cleared by execute_action.
        guy.clear_ai_guard_pos();
        REQUIRE_FALSE( guy.get_ai_guard_pos().has_value() );
        // Persistent still untouched.
        CHECK( guy.guard_pos == permanent_post );

        // Generic refill re-populates cache from persistent.
        guy.regen_ai_cache();
        CHECK( guy.get_ai_guard_pos() == permanent_post );
    }
}

TEST_CASE( "npc_shopkeeper_sleep_wake_return", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    calendar::turn = calendar::turn_zero + 1_hours;
    map &here = get_map();
    // Move player underground so they don't interact with NPC at all
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );

    SECTION( "shopkeeper returns to post after sleep and cache loss" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        guy.set_mission( NPC_MISSION_SHOPKEEP );
        REQUIRE_FALSE( guy.is_player_ally() );

        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();
        REQUIRE( guy.guard_pos == post );

        // Place a bed nearby and make NPC sleepy
        const tripoint_bub_ms bed_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bed_pos, ter_t_floor );
        here.furn_set( bed_pos, furn_f_bed );

        guy.set_sleepiness( 800 );
        guy.set_hunger( 0 );
        guy.set_thirst( 0 );
        guy.set_stored_kcal( guy.get_healthy_kcal() );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );

        // Move toward bed until asleep or 10 turns
        for( int i = 0; i < 10 && !guy.has_effect( effect_sleep ); ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        REQUIRE( guy.has_effect( effect_sleep ) );
        REQUIRE( guy.pos_abs() != post );

        // Simulate cache loss while at bed
        guy.clear_ai_guard_pos();
        REQUIRE_FALSE( guy.get_ai_guard_pos().has_value() );

        // Regen re-fills from persistent post, not bed position
        guy.regen_ai_cache();
        CHECK( guy.get_ai_guard_pos() == post );

        // Wake up and return
        guy.remove_effect( effect_sleep );
        guy.remove_effect( effect_lying_down );
        guy.set_sleepiness( 0 );

        for( int i = 0; i < 20; ++i ) {
            guy.set_moves( 100 );
            guy.move();
            if( guy.pos_abs() == post ) {
                break;
            }
        }
        CHECK( guy.pos_abs() == post );

        // Stay at post on subsequent turns
        for( int i = 0; i < 3; ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.pos_abs() == post );
    }

    SECTION( "shopkeeper at post with no needs stays put" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        guy.set_mission( NPC_MISSION_SHOPKEEP );
        guy.set_hunger( 0 );
        guy.set_thirst( 0 );
        guy.set_stored_kcal( guy.get_healthy_kcal() );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );
        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();

        for( int i = 0; i < 3; ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.pos_abs() == post );
    }

    SECTION( "NO_NPC_FOOD caps unscheduled NPC below DEAD_TIRED" ) {
        override_option no_food( "NO_NPC_FOOD", "true" );
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_sleepiness( static_cast<int>( sleepiness_levels::DEAD_TIRED ) + 50 );
        REQUIRE_FALSE( guy.needs_food() );
        guy.update_needs( 1 );
        CHECK( guy.get_sleepiness() == static_cast<int>( sleepiness_levels::DEAD_TIRED ) - 1 );
    }

    SECTION( "DEAD_TIRED shopkeeper commits to sleep, no oscillation" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        guy.set_mission( NPC_MISSION_SHOPKEEP );
        guy.set_hunger( 0 );
        guy.set_thirst( 0 );
        guy.set_stored_kcal( guy.get_healthy_kcal() );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );
        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();
        here.furn_set( guy.pos_bub() + tripoint( 3, 0, 0 ), furn_f_bed );
        // Sleepiness 800: sleep_urgency 0.8 beats on-shift duty 0.45,
        // so BT says go_to_sleep. While walking to bed (1-3 tiles from
        // post), goal commitment prevents flipping to return_to_guard_pos.
        guy.set_sleepiness( 800 );

        bool oscillated = false;
        bool reached_sleep = false;
        for( int i = 0; i < 20; ++i ) {
            guy.set_moves( 100 );
            guy.move();
            if( guy.has_effect( effect_sleep ) ||
                guy.has_effect( effect_lying_down ) ) {
                reached_sleep = true;
                break;
            }
            if( i > 0 && guy.pos_abs() == post ) {
                oscillated = true;
                break;
            }
        }
        CHECK_FALSE( oscillated );
        CHECK( reached_sleep );
    }

    SECTION( "shopkeeper at post sleeps when tired" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        guy.set_mission( NPC_MISSION_SHOPKEEP );
        guy.set_hunger( 0 );
        guy.set_thirst( 0 );
        guy.set_stored_kcal( guy.get_healthy_kcal() );
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_all_parts_temp_cur( BODYTEMP_NORM );
        guy.regen_ai_cache();
        // Well above TIRED threshold -- BT says go_to_sleep.
        guy.set_sleepiness( 800 );

        guy.set_moves( 100 );
        guy.move();

        CHECK( ( guy.has_effect( effect_sleep ) || guy.has_effect( effect_lying_down ) ) );
    }

    SECTION( "tired-but-not-exhausted shopkeeper stays on duty" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );
        guy.set_mutation( trait_RETURN_TO_START_POS );
        guy.set_mission( NPC_MISSION_SHOPKEEP );
        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();

        // Displace 10 tiles from post. duty_urgency = min(0.5, 10*0.05) = 0.5.
        // sleepiness_urgency = 400/1000 = 0.4. Duty wins.
        guy.setpos( here, guy.pos_bub() + tripoint( 10, 0, 0 ) );
        REQUIRE( guy.pos_abs() != post );
        const int dist_to_post = rl_dist( guy.pos_bub(), here.get_bub( post ) );

        guy.set_sleepiness( 400 );
        guy.set_moves( 100 );
        guy.move();

        // Should move toward post, not sleep
        CHECK( rl_dist( guy.pos_bub(), here.get_bub( post ) ) < dist_to_post );
        CHECK_FALSE( guy.has_effect( effect_sleep ) );
        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    }
}

// Helper: set up an NPC as an intercom operator with a given faction and shift.
static npc &spawn_intercom_operator( const point_bub_ms &pos, const npc_class_id &cls,
                                     const faction_id &fac )
{
    npc &guy = spawn_npc( pos, "test_talker" );
    clear_character( guy, true );
    guy.set_mutation( trait_INTERCOM_OPERATOR );
    guy.myclass = cls;
    guy.set_fac( fac );
    return guy;
}

TEST_CASE( "find_intercom_operator_shift_selection", "[npc][intercom]" )
{
    clear_map_without_vision();

    // Real intercom class IDs with work_hours from JSON.
    // NC_ROBOFAC_INTERCOM_DAY [6,18], NC_ROBOFAC_INTERCOM_NIGHT [18,6].
    SECTION( "noon selects day operator" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &day = spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_robofac );
        npc &night = spawn_intercom_operator( { 52, 50 }, NC_ROBOFAC_INTERCOM_NIGHT, faction_robofac );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        REQUIRE( result != nullptr );
        CHECK( result->getID() == day.getID() );
        ( void )night; // suppress unused
    }
    SECTION( "midnight selects night operator" ) {
        calendar::turn = calendar::turn_zero + 0_hours;
        npc &day = spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_robofac );
        npc &night = spawn_intercom_operator( { 52, 50 }, NC_ROBOFAC_INTERCOM_NIGHT, faction_robofac );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        REQUIRE( result != nullptr );
        CHECK( result->getID() == night.getID() );
        ( void )day;
    }
    SECTION( "boundary 06:00 selects day (start-inclusive)" ) {
        calendar::turn = calendar::turn_zero + 6_hours;
        npc &day = spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_robofac );
        spawn_intercom_operator( { 52, 50 }, NC_ROBOFAC_INTERCOM_NIGHT, faction_robofac );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        REQUIRE( result != nullptr );
        CHECK( result->getID() == day.getID() );
    }
    SECTION( "boundary 18:00 selects night (day end-exclusive)" ) {
        calendar::turn = calendar::turn_zero + 18_hours;
        spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_robofac );
        npc &night = spawn_intercom_operator( { 52, 50 }, NC_ROBOFAC_INTERCOM_NIGHT, faction_robofac );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        REQUIRE( result != nullptr );
        CHECK( result->getID() == night.getID() );
    }
    SECTION( "fallback to awake off-shift when on-shift is asleep" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &day = spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_robofac );
        npc &night = spawn_intercom_operator( { 52, 50 }, NC_ROBOFAC_INTERCOM_NIGHT, faction_robofac );

        // Put the on-shift (day) operator to sleep
        day.add_effect( effect_sleep, 1_hours );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        REQUIRE( result != nullptr );
        // Day is asleep, night is awake -- falls back to night
        CHECK( result->getID() == night.getID() );
    }
    SECTION( "no operators returns nullptr" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        CHECK( result == nullptr );
    }
    SECTION( "wrong faction not selected" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        spawn_intercom_operator( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY, faction_your_followers );

        npc *result = find_intercom_operator( trait_INTERCOM_OPERATOR, faction_robofac );
        CHECK( result == nullptr );
    }
}

// --- Schedule reconciliation tests ---

static npc &spawn_scheduled_npc( const point_bub_ms &pos, const npc_class_id &cls )
{
    npc &guy = spawn_npc( pos, "test_talker" );
    clear_character( guy, true );
    guy.myclass = cls;
    guy.set_mutation( trait_RETURN_TO_START_POS );
    guy.set_mission( NPC_MISSION_SHOPKEEP );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    return guy;
}

TEST_CASE( "schedule_reconciliation_no_npc_food", "[npc][schedule]" )
{
    clear_map_without_vision();
    override_option no_food( "NO_NPC_FOOD", "true" );

    SECTION( "wakes and zeroes sleepiness at shift start" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 100 );
        guy.add_effect( effect_sleep, 1_hours );
        REQUIRE( guy.in_sleep_state() );
        REQUIRE_FALSE( guy.needs_food() );

        guy.reconcile_schedule();

        CHECK_FALSE( guy.in_sleep_state() );
        CHECK( guy.get_sleepiness() == 0 );
    }

    SECTION( "floors sleepiness at off-shift transition" ) {
        calendar::turn = calendar::turn_zero + 20_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 100 );
        REQUIRE_FALSE( guy.needs_food() );

        guy.reconcile_schedule();

        CHECK( guy.get_sleepiness() >= static_cast<int>( sleepiness_levels::TIRED ) );
    }

    SECTION( "on_load sets sleepiness proportional to shift" ) {
        // 12:00 is 6 hours into a [6,18] shift (12h total).
        // Expected: TIRED * 6/12 = TIRED/2
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 0 );
        REQUIRE_FALSE( guy.needs_food() );

        guy.reconcile_schedule_on_load();

        int expected = static_cast<int>( sleepiness_levels::TIRED ) / 2;
        CHECK( guy.get_sleepiness() >= expected - 5 );
        CHECK( guy.get_sleepiness() <= expected + 5 );
    }

    SECTION( "loaded NPC covers full shift then sleeps" ) {
        // Start just before shift end so we don't need a massive time jump.
        calendar::turn = calendar::turn_zero + 17_hours + 59_minutes;
        map &here = get_map();
        clear_avatar();
        get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.update_body( calendar::turn, calendar::turn );
        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();
        REQUIRE( guy.guard_pos == post );

        // Place a bed 3 tiles away for sleep target.
        const tripoint_bub_ms bed_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bed_pos, ter_t_floor );
        here.furn_set( bed_pos, furn_f_bed );

        // On-shift: NPC should stay at post.
        for( int i = 0; i < 5; ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.pos_abs() == post );
        CHECK_FALSE( guy.in_sleep_state() );

        // Cross shift boundary. Small time jump (2 minutes).
        calendar::turn = calendar::turn_zero + 18_hours + 10_seconds;
        guy.update_body( calendar::turn - 10_seconds, calendar::turn );
        guy.npc_update_body();

        CHECK( guy.get_sleepiness() >= static_cast<int>( sleepiness_levels::TIRED ) );

        // BT should now send NPC to sleep.
        bool reached_sleep = false;
        for( int i = 0; i < 20; ++i ) {
            guy.set_moves( 100 );
            guy.move();
            if( guy.has_effect( effect_sleep ) ||
                guy.has_effect( effect_lying_down ) ) {
                reached_sleep = true;
                break;
            }
        }
        CHECK( reached_sleep );
    }
}

TEST_CASE( "schedule_reconciliation_normal_needs", "[npc][schedule]" )
{
    clear_map_without_vision();

    SECTION( "wakes but preserves sleepiness at shift start" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 100 );
        guy.add_effect( effect_sleep, 1_hours );
        REQUIRE( guy.in_sleep_state() );
        REQUIRE( guy.needs_food() );

        guy.reconcile_schedule();

        CHECK_FALSE( guy.in_sleep_state() );
        CHECK( guy.get_sleepiness() == 100 );
    }

    SECTION( "does not floor sleepiness off-shift" ) {
        calendar::turn = calendar::turn_zero + 20_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 50 );
        REQUIRE( guy.needs_food() );

        guy.reconcile_schedule();

        CHECK( guy.get_sleepiness() == 50 );
    }

    SECTION( "on_load does not overwrite sleepiness" ) {
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 300 );
        REQUIRE( guy.needs_food() );

        guy.reconcile_schedule_on_load();

        CHECK( guy.get_sleepiness() == 300 );
    }

    SECTION( "leaves sleeping NPC alone off-shift" ) {
        calendar::turn = calendar::turn_zero + 22_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.add_effect( effect_sleep, 1_hours );
        REQUIRE( guy.in_sleep_state() );

        guy.reconcile_schedule();

        CHECK( guy.in_sleep_state() );
    }
}

TEST_CASE( "npc_update_body_calls_reconcile_schedule", "[npc][schedule]" )
{
    clear_map_without_vision();
    override_option no_food( "NO_NPC_FOOD", "true" );

    // Align to a 10-second boundary so once_every(10_seconds) fires.
    calendar::turn = calendar::turn_zero + 12_hours;
    npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    guy.add_effect( effect_sleep, 1_hours );
    guy.update_body( calendar::turn, calendar::turn );
    REQUIRE( guy.in_sleep_state() );

    // Advance exactly to the next 10-second boundary.
    calendar::turn += 10_seconds;
    guy.npc_update_body();

    CHECK_FALSE( guy.in_sleep_state() );
}

// --- Trade delegate tests ---

TEST_CASE( "trade_delegate", "[npc][trade]" )
{
    clear_map_without_vision();

    SECTION( "default is self" ) {
        npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( guy, true );

        CHECK( &guy.get_trade_delegate() == &guy );
    }

    SECTION( "intercom operator returns supply clerk" ) {
        npc &op = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( op, true );
        op.set_mutation( trait_INTERCOM_OPERATOR );
        op.set_fac( faction_robofac );

        npc &clerk = spawn_npc( { 52, 50 }, "test_talker" );
        clear_character( clerk, true );
        clerk.set_mutation( trait_TRADE_BACKEND );
        clerk.set_fac( faction_robofac );

        CHECK( &op.get_trade_delegate() == &clerk );
    }

    SECTION( "no clerk falls back to self" ) {
        npc &op = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( op, true );
        op.set_mutation( trait_INTERCOM_OPERATOR );
        op.set_fac( faction_robofac );

        CHECK( &op.get_trade_delegate() == &op );
    }

    SECTION( "ignores non-backend shopkeepers" ) {
        npc &op = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( op, true );
        op.set_mutation( trait_INTERCOM_OPERATOR );
        op.set_fac( faction_robofac );

        // The intended backend.
        npc &clerk = spawn_npc( { 52, 50 }, "test_talker" );
        clear_character( clerk, true );
        clerk.set_mutation( trait_TRADE_BACKEND );
        clerk.set_fac( faction_robofac );

        // Another robofac shopkeeper (no TRADE_BACKEND).
        npc &other = spawn_npc( { 54, 50 }, "test_talker" );
        clear_character( other, true );
        other.myclass = test_shop_class;
        other.set_fac( faction_robofac );

        CHECK( &op.get_trade_delegate() == &clerk );
    }

    SECTION( "both operators share the same backend" ) {
        npc &day = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( day, true );
        day.set_mutation( trait_INTERCOM_OPERATOR );
        day.set_fac( faction_robofac );

        npc &night = spawn_npc( { 52, 50 }, "test_talker" );
        clear_character( night, true );
        night.set_mutation( trait_INTERCOM_OPERATOR );
        night.set_fac( faction_robofac );

        npc &clerk = spawn_npc( { 54, 50 }, "test_talker" );
        clear_character( clerk, true );
        clerk.set_mutation( trait_TRADE_BACKEND );
        clerk.set_fac( faction_robofac );

        CHECK( &day.get_trade_delegate() == &clerk );
        CHECK( &night.get_trade_delegate() == &clerk );
        CHECK( &day.get_trade_delegate() == &night.get_trade_delegate() );
    }
}

TEST_CASE( "intercom_shopkeeper_isolation", "[npc][trade][intercom]" )
{
    clear_map_without_vision();
    SECTION( "operators are not shopkeepers, clerk is" ) {
        npc &day = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( day, true );
        day.myclass = NC_ROBOFAC_INTERCOM_DAY;
        day.set_fac( faction_robofac );

        npc &night = spawn_npc( { 52, 50 }, "test_talker" );
        clear_character( night, true );
        night.myclass = NC_ROBOFAC_INTERCOM_NIGHT;
        night.set_fac( faction_robofac );

        npc &clerk = spawn_npc( { 54, 50 }, "test_talker" );
        clear_character( clerk, true );
        clerk.myclass = NC_ROBOFAC_INTERCOM_SUPPLY;
        clerk.set_fac( faction_robofac );

        CHECK_FALSE( day.is_shopkeeper() );
        CHECK_FALSE( night.is_shopkeeper() );
        CHECK( clerk.is_shopkeeper() );
    }

    SECTION( "shop_restock is no-op for non-shopkeeper operator" ) {
        npc &day = spawn_npc( { 50, 50 }, "test_talker" );
        clear_character( day, true );
        day.myclass = NC_ROBOFAC_INTERCOM_DAY;
        day.set_fac( faction_robofac );
        day.restock = calendar::turn_zero;

        day.shop_restock();

        // restock timestamp should be unchanged: shop_restock() is a
        // no-op for non-shopkeepers (is_shopkeeper() returns false).
        CHECK( day.restock == calendar::turn_zero );
    }
}

TEST_CASE( "shift_start_clears_stale_sleep_commitment", "[npc][schedule]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );
    SECTION( "already sleeping at shift start, duty wins after wake" ) {
        // Sleepiness 400: urgency 0.4, below on-shift duty at post (0.45).
        // reconcile_schedule clears the stale go_to_sleep commitment so
        // the BT picks duty instead of sending the NPC back to bed.
        calendar::turn = calendar::turn_zero + 12_hours;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 400 );
        guy.add_effect( effect_sleep, 1_hours );
        guy.add_effect( effect_lying_down, 1_hours );
        guy.set_committed_goal_for_test( "go_to_sleep" );
        guy.regen_ai_cache();
        const tripoint_abs_ms post = guy.pos_abs();

        REQUIRE( guy.in_sleep_state() );
        REQUIRE( guy.needs_food() );
        REQUIRE( guy.guard_pos == post );

        guy.reconcile_schedule();

        CHECK_FALSE( guy.in_sleep_state() );
        CHECK( guy.get_sleepiness() == 400 );
        CHECK( guy.get_committed_goal().empty() );

        // Gameplay outcome: NPC stays at post instead of heading to bed.
        for( int i = 0; i < 3; ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.pos_abs() == post );
        CHECK_FALSE( guy.in_sleep_state() );
    }

    SECTION( "walking toward bed at shift start" ) {
        // Off-shift, NPC committed to sleep but not sleeping yet.
        calendar::turn = calendar::turn_zero + 5_hours + 50_minutes;
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 400 );  // sleep_urgency 0.4 < duty_urgency 0.45
        guy.regen_ai_cache();
        guy.set_committed_goal_for_test( "go_to_sleep" );

        REQUIRE_FALSE( guy.in_sleep_state() );
        REQUIRE( guy.needs_food() );

        // Advance to on-shift.
        calendar::turn = calendar::turn_zero + 6_hours + 10_minutes;
        guy.set_moves( 100 );
        guy.move();

        // on shift post blocks sleep, so should_interrupt ends the pursuit
        CHECK( guy.get_committed_goal() != "go_to_sleep" );
    }

    SECTION( "a sleep commitment that is already met ends" ) {
        // off shift, duty irrelevant; sleepiness below TIRED, sleep need met
        calendar::turn = calendar::turn_zero + 20_hours; // off-shift [6,18]
        npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
        guy.set_sleepiness( 100 );  // below TIRED (191): can_sleep fails
        guy.regen_ai_cache();
        guy.set_committed_goal_for_test( "go_to_sleep" );

        REQUIRE( guy.get_committed_goal() == "go_to_sleep" );

        guy.set_moves( 100 );
        guy.move();

        CHECK( guy.get_committed_goal() != "go_to_sleep" );
    }
}

TEST_CASE( "hold_position_commitment_completes_off_shift", "[npc][schedule]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );
    // Near end of shift.
    calendar::turn = calendar::turn_zero + 17_hours + 50_minutes;
    npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    // Low needs so BT returns idle off-shift, not go_to_sleep.
    guy.set_sleepiness( 0 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.update_body( calendar::turn, calendar::turn );
    guy.regen_ai_cache();
    REQUIRE( guy.guard_pos == guy.pos_abs() );
    REQUIRE( guy.needs_food() );

    guy.set_committed_goal_for_test( "hold_position" );

    // Advance past shift end.
    calendar::turn = calendar::turn_zero + 18_hours + 10_minutes;

    guy.set_moves( 100 );
    guy.move();

    // BT returns idle (off-shift, no urgent needs). hold_position
    // should complete because BT no longer returns hold_position.
    CHECK( guy.get_committed_goal() != "hold_position" );
}

TEST_CASE( "intercom_operators_have_IGNORE_SOUND", "[npc][schedule]" )
{
    clear_map_without_vision();

    npc &day = spawn_npc( { 50, 50 }, "robofac_intercom_day" );
    CHECK( day.has_trait( trait_IGNORE_SOUND ) );

    npc &night = spawn_npc( { 52, 50 }, "robofac_intercom_night" );
    CHECK( night.has_trait( trait_IGNORE_SOUND ) );
}

TEST_CASE( "off_shift_displaced_npc_does_not_return_to_post", "[npc][schedule]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );
    // Off-shift, low needs so BT returns "idle".
    calendar::turn = calendar::turn_zero + 20_hours;
    npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    guy.set_sleepiness( 0 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.update_body( calendar::turn, calendar::turn );
    guy.regen_ai_cache();

    const tripoint_abs_ms post = guy.pos_abs();
    REQUIRE( guy.guard_pos == post );
    REQUIRE( guy.needs_food() );

    // Displace the NPC 5 tiles from their guard post.
    guy.setpos( here, tripoint_bub_ms( 55, 50, 0 ) );
    // Pin overmap goal to current OMT so the is_stationary path
    // yields npc_pause rather than npc_goto_destination.
    guy.goal = guy.pos_abs_omt();
    guy.regen_ai_cache();
    const tripoint_abs_ms displaced = guy.pos_abs();

    REQUIRE( displaced != post );
    REQUIRE( guy.get_effective_guard_pos() == post );

    for( int i = 0; i < 3; ++i ) {
        guy.set_moves( 100 );
        guy.move();
    }

    CHECK( guy.pos_abs() == displaced );
}

TEST_CASE( "return_to_start_pos_npc_still_uses_legacy_fallback", "[npc][schedule]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    // RETURN_TO_START_POS + SHELTER. BT duty fires, same result as before.
    guy.set_mutation( trait_RETURN_TO_START_POS );
    guy.set_mission( NPC_MISSION_SHELTER );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    const tripoint_abs_ms post = guy.pos_abs();
    REQUIRE( guy.guard_pos == post );

    // Displace the NPC.
    guy.setpos( here, tripoint_bub_ms( 55, 50, 0 ) );
    guy.goal = guy.pos_abs_omt();
    guy.regen_ai_cache();
    const int initial_dist = rl_dist( guy.pos_bub(), here.get_bub( post ) );

    REQUIRE( guy.pos_abs() != post );

    // First tick commits to return_to_guard_pos.
    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() == "return_to_guard_pos" );

    for( int i = 0; i < 2; ++i ) {
        guy.set_moves( 100 );
        guy.move();
    }

    CHECK( rl_dist( guy.pos_bub(), here.get_bub( post ) ) < initial_dist );
}

TEST_CASE( "follow_player_commitment_lifecycle", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 65, 50, 0 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) > 4 );

    SECTION( "committed_goal set to follow_player when far" ) {
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "follow_player" );
    }
    SECTION( "committed_goal clears when within follow_distance" ) {
        for( int i = 0; i < 20; ++i ) {
            guy.set_moves( 100 );
            guy.move();
            if( rl_dist( guy.pos_abs(), get_player_character().pos_abs() )
                <= guy.follow_distance() ) {
                break;
            }
        }
        REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() )
                 <= guy.follow_distance() );
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal().empty() );
    }
}

TEST_CASE( "temp_anchor_return_after_bt_idle", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_mission( NPC_MISSION_NULL );
    guy.set_attitude( NPCATT_NULL );
    guy.guard_pos = std::nullopt;

    // NPC displaced from origin by sound investigation, temp anchor set.
    const tripoint_abs_ms anchor = guy.pos_abs();
    guy.setpos( here, tripoint_bub_ms( 55, 50, 0 ) );
    guy.set_ai_guard_pos( anchor );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.goal = guy.pos_abs_omt();
    guy.regen_ai_cache();

    REQUIRE( guy.pos_abs() != anchor );
    REQUIRE( guy.get_effective_guard_pos() == anchor );
    REQUIRE_FALSE( guy.get_guard_post().has_value() );

    // Idle dispatch sees temp anchor, routes npc_return_to_guard_pos.
    for( int i = 0; i < 10; ++i ) {
        guy.set_moves( 100 );
        guy.move();
        if( guy.pos_abs() == anchor ) {
            break;
        }
    }

    CHECK( guy.pos_abs() == anchor );
}

TEST_CASE( "bt_idle_falls_through_to_cascade_goto", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    // Player within follow_distance, so BT returns idle.
    get_player_character().setpos( here, tripoint_bub_ms( 52, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_mission( NPC_MISSION_NULL );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    // Clear after regen so RETURN_TO_START_POS doesn't repopulate.
    guy.regen_ai_cache();
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    REQUIRE_FALSE( guy.get_effective_guard_pos().has_value() );
    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) <= guy.follow_distance() );

    // Player-ordered goto.
    const tripoint_abs_ms target = guy.pos_abs() + tripoint( 5, 0, 0 );
    guy.goto_to_this_pos = target;

    guy.set_moves( 100 );
    guy.move();

    CHECK( guy.get_committed_goal() == "goto_ordered_position" );
    CHECK( rl_dist( guy.pos_abs(), target ) < 5 );
}

TEST_CASE( "recruited_follower_with_guard_pos_follows_player", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();

    // Player west, guard post east. NPC at center.
    const tripoint_bub_ms npc_pos( 50, 50, 0 );
    const tripoint_bub_ms player_pos( 40, 50, 0 );
    get_player_character().setpos( here, player_pos );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, npc_pos );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    const tripoint_abs_ms post = guy.pos_abs() + tripoint( 10, 0, 0 );
    guy.set_guard_pos( post );
    calendar::turn = calendar::turn_zero + 12_hours;
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( guy.myclass.is_valid() );
    const auto &[wh_start, wh_end] = guy.myclass.obj().get_work_hours();
    REQUIRE( ( wh_start == 0 && wh_end == 24 ) );
    REQUIRE( guy.get_guard_post().has_value() );
    REQUIRE( guy.is_walking_with() );
    REQUIRE( guy.pos_abs() != post );
    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) > 4 );

    SECTION( "BT picks follow_player, suppresses duty" ) {
        behavior::character_oracle_t oracle( &guy );
        CHECK( oracle.on_shift( "" ) == behavior::status_t::failure );
        CHECK( oracle.displaced_from_post( "" ) == behavior::status_t::failure );
        CHECK( oracle.duty_urgency( "" ) == Approx( 0.0f ) );
        CHECK( oracle.npc_is_following( "" ) == behavior::status_t::running );
        behavior::tree decision_tree;
        decision_tree.add( &behavior_node_t_npc_decision.obj() );
        CHECK( decision_tree.tick( &oracle ) == "follow_player" );
    }
    SECTION( "live turns: NPC closes distance to player, not post" ) {
        const int initial_dist_post = rl_dist( guy.pos_abs(), post );
        const int initial_dist_player = rl_dist( guy.pos_abs(),
                                        get_player_character().pos_abs() );
        for( int i = 0; i < 3; ++i ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( rl_dist( guy.pos_abs(), get_player_character().pos_abs() )
               < initial_dist_player );
        CHECK( rl_dist( guy.pos_abs(), post ) >= initial_dist_post );
    }
}

TEST_CASE( "follow_only_engages_follow_regardless_of_rules", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, 0 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_attitude( NPCATT_NULL );
    // Simulate a stale "move freely" toggle from a prior interaction:
    // base flag cleared. Mission-attached follow must engage anyway,
    // since follow_close controls spacing, not whether-to-follow.
    guy.rules.clear_flag( ally_rule::follow_close );
    REQUIRE_FALSE( guy.rules.has_flag( ally_rule::follow_close ) );

    talk_function::follow_only( guy );

    CHECK( guy.get_attitude() == NPCATT_FOLLOW );
    CHECK( guy.can_follow_player_now() );
    // Loose-follow radius applies because follow_close stays cleared.
    CHECK( guy.desired_follow_radius() == 6 );
}

// follower out of player's reach, committed to following
static npc &spawn_follower_away_from_player()
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 65, 50, 0 ) );
    calendar::turn = calendar::turn_zero + 12_hours;

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) > 4 );

    guy.set_moves( 100 );
    guy.move();
    REQUIRE( guy.get_committed_goal() == "follow_player" );
    return guy;
}

// Simulate assign_guard: guard current tile.
static void guard_current_tile( npc &guy )
{
    const tripoint_abs_ms pre_assign_pos = guy.pos_abs();
    guy.set_attitude( NPCATT_NULL );
    guy.set_mission( NPC_MISSION_GUARD_ALLY );
    guy.set_omt_destination();
    REQUIRE( guy.get_guard_post().has_value() );
    REQUIRE( *guy.get_guard_post() == pre_assign_pos );
    REQUIRE( guy.myclass.is_valid() );
    const auto &[wh_start2, wh_end2] = guy.myclass.obj().get_work_hours();
    REQUIRE( ( wh_start2 == 0 && wh_end2 == 24 ) );
}

TEST_CASE( "guard_assignment_clears_follow_commitment", "[npc][behavior]" )
{
    npc &guy = spawn_follower_away_from_player();
    const tripoint_abs_ms pre_assign_pos = guy.pos_abs();
    guard_current_tile( guy );

    // follow commitment ends and hold_position is adopted in the same turn
    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() == "hold_position" );
    CHECK( guy.pos_abs() == pre_assign_pos );

    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() == "hold_position" );
    CHECK( guy.pos_abs() == pre_assign_pos );
}

TEST_CASE( "guard_told_to_craft_returns_to_its_post", "[npc][behavior]" )
{
    npc &guy = spawn_follower_away_from_player();
    map &here = get_map();
    const tripoint_abs_ms post = guy.pos_abs();
    guard_current_tile( guy );
    guy.set_moves( 100 );
    guy.move();
    REQUIRE( guy.get_committed_goal() == "hold_position" );
    REQUIRE( guy.pos_abs() == post );

    // told to craft three steps from its post
    guy.setpos( here, here.get_bub( post ) + tripoint::east * 3 );
    const tripoint_abs_ms work_spot = guy.pos_abs();
    // light to craft by
    set_time( calendar::turn_zero + 12_hours );
    guy.learn_recipe( &recipe_cudgel_simple.obj() );
    guy.i_add( item( itype_2x4 ) );
    // a no-fail craft finishes on time
    guy.set_mutation( trait_DEBUG_CNF );
    guy.make_craft( recipe_cudgel_simple, 1 );
    REQUIRE( guy.has_player_activity() );
    const auto back_on_guard = [&]() {
        run_npc_turns( guy, 30, [&]( const npc & n ) {
            return n.pos_abs() == post;
        } );
        CHECK( guy.pos_abs() == post );
        CHECK( guy.is_guarding() );
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "hold_position" );
        CHECK( guy.pos_abs() == post );
    };
    // the guard's own mission is back before anything reads it
    const auto on_guard_mission = [&]() {
        CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
        CHECK( guy.get_attitude() != NPCATT_ACTIVITY );
        CHECK( guy.is_on_shift() );
    };

    SECTION( "guard crafts where it's told, then goes back to post" ) {
        run_npc_turns( guy, 10 );
        CHECK( guy.pos_abs() == work_spot );
        REQUIRE( guy.get_item_to_craft() );
        CHECK( guy.get_item_to_craft()->item_counter > 0 );
        // few turns from done: item_counter counts to 10000000
        guy.get_item_to_craft()->item_counter = 9990000;
        run_npc_turns( guy, 20, []( const npc & n ) {
            return !n.has_player_activity();
        } );
        CHECK( guy.has_amount( itype_cudgel, 1 ) );
        on_guard_mission();
        back_on_guard();
    }
    SECTION( "player calls the craft off" ) {
        run_npc_turn( guy );
        talk_function::revert_activity( guy );
        on_guard_mission();
        back_on_guard();
    }
    SECTION( "craft interrupted" ) {
        run_npc_turn( guy );
        guy.cancel_activity();
        on_guard_mission();
        back_on_guard();
    }
    SECTION( "tired guard's craft interrupted" ) {
        run_npc_turn( guy );
        guy.set_sleepiness( static_cast<int>( sleepiness_levels::DEAD_TIRED ) );
        guy.cancel_activity();
        on_guard_mission();
        guy.set_moves( 100 );
        guy.move();
        CAPTURE( guy.get_committed_goal() );
        on_guard_mission();
    }
    SECTION( "monster next to the crafting guard is still its target" ) {
        run_npc_turn( guy );
        // follow_close would leave the fight to the player
        guy.rules.clear_flag( ally_rule::follow_close );
        guy.rules.engagement = combat_engagement::ALL;
        monster &zed = spawn_test_monster( "mon_zombie_brute_shocker", guy.pos_bub() + point::east );
        here.build_map_cache( 0 );
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_ai_danger() > NPC_DANGER_VERY_LOW );
        CHECK( guy.current_target() == &zed );
        CHECK( guy.get_moves() < 100 );
    }
}

TEST_CASE( "player_embarks_clears_follow_commitment", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    Character &pc = get_player_character();
    pc.setpos( here, tripoint_bub_ms( 65, 50, 0 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( rl_dist( guy.pos_abs(), pc.pos_abs() ) > 4 );

    guy.set_moves( 100 );
    guy.move();
    REQUIRE( guy.get_committed_goal() == "follow_player" );

    // Player boards a vehicle.
    vehicle *veh = here.add_vehicle( vehicle_prototype_test_rv, pc.pos_bub(),
                                     0_degrees, 100, veh_spawn_status::UNDAMAGED );
    REQUIRE( veh != nullptr );
    here.board_vehicle( pc.pos_bub(), &pc );
    REQUIRE( pc.in_vehicle );
    on_out_of_scope leave_vehicle( [&]() {
        here.unboard_vehicle( pc.pos_bub() );
    } );
    REQUIRE_FALSE( guy.in_vehicle );

    // Vehicle mismatch clears follow commitment.
    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() != "follow_player" );
}

// Followers wait while the player is in a moving vehicle: don't path into
// the vehicle's trajectory, don't try to board until the player parks.
TEST_CASE( "follower_yields_to_moving_player_vehicle", "[npc][behavior][vehicle]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    Character &pc = get_player_character();
    pc.setpos( here, tripoint_bub_ms( 65, 50, 0 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();

    vehicle *veh = here.add_vehicle( vehicle_prototype_test_rv, pc.pos_bub(),
                                     0_degrees, 100, veh_spawn_status::UNDAMAGED );
    REQUIRE( veh != nullptr );
    here.board_vehicle( pc.pos_bub(), &pc );
    REQUIRE( pc.in_vehicle );
    on_out_of_scope leave_vehicle( [&]() {
        here.unboard_vehicle( pc.pos_bub() );
    } );
    REQUIRE_FALSE( guy.in_vehicle );

    behavior::character_oracle_t oracle( &guy );

    SECTION( "parked: embark fires" ) {
        veh->velocity = 0;
        CHECK( oracle.npc_should_embark( "" ) == behavior::status_t::running );
        CHECK( oracle.npc_embark_urgency( "" ) > 0.0f );
    }
    SECTION( "moving: follow and embark both fail, NPC waits" ) {
        veh->velocity = 800;
        CHECK( oracle.npc_is_following( "" ) == behavior::status_t::failure );
        CHECK( oracle.npc_following_urgency( "" ) == Approx( 0.0f ) );
        CHECK( oracle.npc_should_embark( "" ) == behavior::status_t::failure );
        CHECK( oracle.npc_embark_urgency( "" ) == Approx( 0.0f ) );

        const tripoint_abs_ms before = guy.pos_abs();
        guy.set_moves( 100 );
        guy.move();
        // BT picks idle, dispatch returns npc_pause; NPC stays put.
        CHECK( guy.pos_abs() == before );
        guy.set_moves( -50 );
        const int decisions = guy.decisions_made();
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
        CHECK( guy.decisions_made() == decisions + 1 );
        CHECK( guy.get_moves() <= 0 );
        CHECK( guy.pos_abs() == before );
        CHECK_FALSE( guy.in_vehicle );
    }
}

// A close follower with no active combat action engages a hostile target in
// range instead of standing idle.
TEST_CASE( "follower_in_range_engages_target", "[npc][behavior][combat]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    Character &pc = get_player_character();
    pc.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );

    npc &guy = spawn_npc( { 49, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 49, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_wielded_item( item( itype_bat ) );

    // Hostile zombie just past the player, within follow radius of NPC.
    const tripoint_bub_ms zpos = pc.pos_bub() + point::east;
    spawn_test_monster( "mon_zombie_brute_shocker", zpos );
    here.build_map_cache( 0 );
    guy.regen_ai_cache();
    REQUIRE( guy.get_ai_danger() > NPC_DANGER_VERY_LOW );
    REQUIRE( rl_dist( guy.pos_abs(), pc.pos_abs() ) <= guy.desired_follow_radius() );

    guy.set_moves( 100 );
    guy.move();
    // Engaged target consumes moves; idle pause would leave them at 100.
    CHECK( guy.get_moves() < 100 );
}

// A fleeing follower close to the player keeps fleeing and is not pulled
// into combat by the engagement hook.
TEST_CASE( "fleeing_follower_not_forced_to_attack", "[npc][behavior][combat]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    Character &pc = get_player_character();
    pc.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );

    npc &guy = spawn_npc( { 49, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 49, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_wielded_item( item( itype_bat ) );

    const tripoint_bub_ms zpos = pc.pos_bub() + point::east;
    monster &zomb = spawn_test_monster( "mon_zombie_brute_shocker", zpos );
    here.build_map_cache( 0 );

    guy.add_effect( effect_npc_run_away, 5_turns );
    guy.regen_ai_cache();
    REQUIRE( guy.has_effect( effect_npc_run_away ) );
    REQUIRE( guy.get_ai_danger() > NPC_DANGER_VERY_LOW );
    REQUIRE( rl_dist( guy.pos_abs(), pc.pos_abs() ) <= guy.desired_follow_radius() );

    const int dist_before = rl_dist( guy.pos_abs(), zomb.pos_abs() );
    guy.set_moves( 100 );
    guy.move();
    const int dist_after = rl_dist( guy.pos_abs(), zomb.pos_abs() );
    // Fleeing NPC must not be forced into method_of_attack; distance to
    // monster must not decrease (flee path moves away from target).
    CHECK( dist_after >= dist_before );
}

TEST_CASE( "goto_order_beats_generic_follow", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    // Player west, goto target east -- opposite directions.
    get_player_character().setpos( here, tripoint_bub_ms( 40, 50, 0 ) );
    const tripoint_abs_ms goto_target = guy.pos_abs() + tripoint( 10, 0, 0 );
    guy.goto_to_this_pos = goto_target;

    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() )
             > guy.follow_distance() );
    REQUIRE( guy.goto_to_this_pos.has_value() );

    const int initial_dist_goto = rl_dist( guy.pos_abs(), goto_target );

    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() == "goto_ordered_position" );

    for( int i = 0; i < 2; ++i ) {
        guy.set_moves( 100 );
        guy.move();
    }

    // Moved east toward goto, not west toward player.
    CHECK( guy.pos_bub().x() > 50 );
    CHECK( rl_dist( guy.pos_abs(), goto_target ) < initial_dist_goto );
}

TEST_CASE( "follow_close_beats_fetching_item", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    // Player west, pending pickup east -- opposite directions.
    get_player_character().setpos( here, tripoint_bub_ms( 40, 50, 0 ) );
    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() )
             > guy.follow_distance() );

    guy.fetching_item = true;
    guy.wanted_item_pos = tripoint_bub_ms( 55, 50, 0 );

    guy.set_moves( 100 );
    guy.move();

    // Follow wins over item pickup, matching old cascade ordering.
    CHECK( guy.pos_bub().x() < 50 );
}

TEST_CASE( "activity_npc_without_task_reverts_to_follower", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_ACTIVITY );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.assigned_camp = std::nullopt;
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( guy.get_attitude() == NPCATT_ACTIVITY );
    REQUIRE_FALSE( guy.activity );

    guy.set_moves( 100 );
    guy.move();

    // Cascade revert: ally without camp reverts to FOLLOW.
    CHECK( guy.get_attitude() == NPCATT_FOLLOW );
    CHECK( guy.get_committed_goal().empty() );
}

TEST_CASE( "stationary_npc_bt_idle_pauses", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, -2 ) );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_attitude( NPCATT_NULL );
    guy.set_mission( NPC_MISSION_SHELTER );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.goal = guy.pos_abs_omt();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    REQUIRE( guy.is_stationary( true ) );
    const tripoint_abs_ms start_pos = guy.pos_abs();

    guy.set_moves( 100 );
    guy.move();

    CHECK( guy.get_committed_goal().empty() );
    CHECK( guy.pos_abs() == start_pos );
}

TEST_CASE( "leader_npc_leads_not_follows", "[npc][behavior]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_LEAD );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );

    // Player 5 tiles west. Destination east.
    get_player_character().setpos( here, tripoint_bub_ms( 45, 50, 0 ) );
    guy.goal = project_to<coords::omt>( guy.pos_abs() + tripoint( 10 * SEEX, 0, 0 ) );
    guy.regen_ai_cache();

    REQUIRE( guy.is_leader() );
    REQUIRE( guy.is_player_ally() );
    REQUIRE( guy.has_omt_destination() );
    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) < 12 );

    for( int i = 0; i < 3; ++i ) {
        guy.set_moves( 100 );
        guy.move();
    }

    CHECK( guy.get_committed_goal() != "follow_player" );
    // Did not move toward player (west). Either moved east or stayed put.
    CHECK( guy.pos_bub().x() >= 50 );
}

TEST_CASE( "leader_npc_waits_when_player_far", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_LEAD );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_mission( NPC_MISSION_NULL );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );

    // Player 15 tiles west (>= 12, triggers "keep up").
    get_player_character().setpos( here, tripoint_bub_ms( 35, 50, 0 ) );
    guy.goal = project_to<coords::omt>( guy.pos_abs() + tripoint( 10 * SEEX, 0, 0 ) );
    guy.regen_ai_cache();

    REQUIRE( guy.is_leader() );
    REQUIRE( guy.is_player_ally() );
    REQUIRE( rl_dist( guy.pos_abs(), get_player_character().pos_abs() ) >= 12 );

    const tripoint_abs_ms start_pos = guy.pos_abs();
    guy.set_moves( 100 );
    guy.move();

    // Leader should pause and gain catch_up effect, NOT follow.
    CHECK( guy.pos_abs() == start_pos );
    CHECK( guy.get_committed_goal() != "follow_player" );
    CHECK( guy.has_effect( effect_catch_up ) );
}

// --- Camp resident state split tests ---

TEST_CASE( "camp_resident_is_not_guarding", "[npc][camp]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_map();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_mission( NPC_MISSION_CAMP_RESIDENT );

    SECTION( "not guarding" ) {
        CHECK_FALSE( guy.is_guarding() );
    }
    SECTION( "is player ally" ) {
        CHECK( guy.is_player_ally() );
    }
    SECTION( "not stationary" ) {
        CHECK_FALSE( guy.is_stationary( true ) );
    }
    SECTION( "describe_mission" ) {
        CHECK( guy.describe_mission().find( "guarding" ) == std::string::npos );
    }
}

TEST_CASE( "camp_resident_does_not_oscillate", "[npc][camp]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_NULL );
    guy.set_mission( NPC_MISSION_CAMP_RESIDENT );
    guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( 0 );
    guy.set_stored_kcal( guy.get_healthy_kcal() );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.regen_ai_cache();

    for( int i = 0; i < 10; ++i ) {
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() != "return_to_guard_pos" );
    }
}

TEST_CASE( "camp_resident_guard_transitions", "[npc][camp]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_mission( NPC_MISSION_CAMP_RESIDENT );
    const tripoint_abs_omt camp_pos = project_to<coords::omt>( guy.pos_abs() );
    guy.assigned_camp = camp_pos;
    guy.guard_pos = std::nullopt;
    guy.clear_ai_guard_pos();
    const auto save_and_load_as = [&guy, &here]( const int version ) {
        std::ostringstream os;
        JsonOut jsout( os );
        guy.serialize( jsout );
        restore_on_out_of_scope<int> loading_version( savegame_loading_version );
        savegame_loading_version = version;
        guy.setID( character_id(), true );
        guy.deserialize( json_loader::from_string( os.str() ).get_object() );
        guy.on_load( &here );
    };

    SECTION( "assign_guard overrides to GUARD_ALLY" ) {
        talk_function::assign_guard( guy );
        CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
        CHECK( guy.assigned_camp.has_value() );
        CHECK( guy.get_guard_post().has_value() );
    }
    SECTION( "return_to_camp_duties at camp: no travel" ) {
        talk_function::assign_guard( guy );
        talk_function::return_to_camp_duties( guy );
        CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK( guy.assigned_camp == camp_pos );
        CHECK_FALSE( guy.get_guard_post().has_value() );
        CHECK( guy.goal == npc::no_goal_point );
        CHECK( guy.omt_path.empty() );
    }
    SECTION( "return_to_camp_duties away from camp: sets goal" ) {
        // middle of next overmap tile east, wherever map's origin lies
        const tripoint_abs_ms away = project_to<coords::ms>( camp_pos + point::east ) +
                                     point( SEEX, SEEY );
        REQUIRE( here.inbounds( away ) );
        guy.setpos( here, here.get_bub( away ) );
        REQUIRE( guy.pos_abs_omt() != camp_pos );
        talk_function::assign_guard( guy );
        talk_function::return_to_camp_duties( guy );
        CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK( guy.goal == camp_pos );
        // omt_path may be empty if overmap pathfinding has no data,
        // but goal is set so the NPC will path on next move().
    }
    SECTION( "stop_guard recalls but preserves camp" ) {
        talk_function::assign_guard( guy );
        talk_function::stop_guard( guy );
        CHECK( guy.mission == NPC_MISSION_NULL );
        // Camp assignment preserved so player can send NPC back later.
        CHECK( guy.assigned_camp == camp_pos );
    }
    SECTION( "a follower told to guard still guards after a save and load" ) {
        talk_function::stop_guard( guy );
        REQUIRE( guy.get_attitude() == NPCATT_FOLLOW );
        talk_function::assign_guard( guy );
        REQUIRE( guy.mission == NPC_MISSION_GUARD_ALLY );
        const std::optional<tripoint_abs_ms> post = guy.get_guard_post();
        REQUIRE( post.has_value() );

        save_and_load_as( savegame_version );

        CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
        CHECK( guy.get_guard_post() == post );
        CHECK( guy.assigned_camp == camp_pos );
        CHECK( guy.chatbin.first_topic == "TALK_FRIEND_GUARD_CAMP" );
    }
    GIVEN( "camp member on guard duty" ) {
        talk_function::assign_guard( guy );
        REQUIRE( guy.mission == NPC_MISSION_GUARD_ALLY );
        const std::optional<tripoint_abs_ms> post = guy.get_guard_post();
        REQUIRE( post.has_value() );

        WHEN( "loaded from a version 38 save" ) {
            save_and_load_as( 38 );
            THEN( "becomes camp resident of the same camp" ) {
                CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
                CHECK_FALSE( guy.get_guard_post().has_value() );
                CHECK( guy.assigned_camp == camp_pos );
                CHECK( guy.chatbin.first_topic == "TALK_FRIEND_CAMP_RESIDENT" );
            }
        }
        WHEN( "loaded from a version 38 save with movement state" ) {
            guy.goal = project_to<coords::omt>( guy.pos_abs() + tripoint( 10 * SEEX, 0, 0 ) );
            guy.omt_path.push_back( guy.goal );
            guy.path.push_back( here.get_bub( tripoint_abs_ms( 55, 50, 0 ) ) );
            guy.chair_pos = guy.pos_abs() + tripoint( 3, 0, 0 );
            guy.wander_pos = guy.pos_abs() + tripoint( -2, 0, 0 );
            save_and_load_as( 38 );
            THEN( "movement state is cleared" ) {
                CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
                CHECK( guy.goal == npc::no_goal_point );
                CHECK( guy.omt_path.empty() );
                CHECK( guy.path.empty() );
                CHECK_FALSE( guy.chair_pos.has_value() );
                CHECK_FALSE( guy.wander_pos.has_value() );
            }
        }
        WHEN( "loaded from a version 39 save" ) {
            save_and_load_as( 39 );
            THEN( "still guards the same post" ) {
                CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
                CHECK( guy.get_guard_post() == post );
                CHECK( guy.assigned_camp == camp_pos );
                CHECK( guy.chatbin.first_topic == "TALK_FRIEND_GUARD_CAMP" );
            }
        }
    }
    GIVEN( "camp guard working on an activity" ) {
        talk_function::assign_guard( guy );
        guy.set_mission( NPC_MISSION_ACTIVITY );
        REQUIRE( guy.previous_mission == NPC_MISSION_GUARD_ALLY );

        WHEN( "loaded from a version 38 save" ) {
            save_and_load_as( 38 );
            THEN( "keeps the activity, returns to camp duties after it" ) {
                CHECK( guy.mission == NPC_MISSION_ACTIVITY );
                CHECK( guy.previous_mission == NPC_MISSION_CAMP_RESIDENT );
            }
        }
    }
    GIVEN( "guard without a camp" ) {
        guy.assigned_camp = std::nullopt;
        talk_function::assign_guard( guy );
        REQUIRE( guy.mission == NPC_MISSION_GUARD_ALLY );

        WHEN( "loaded from a version 38 save" ) {
            save_and_load_as( 38 );
            THEN( "still guards" ) {
                CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
            }
        }
    }
    SECTION( "return_to_camp_duties clears stale movement state" ) {
        talk_function::assign_guard( guy );
        guy.chair_pos = guy.pos_abs() + tripoint( 3, 0, 0 );
        guy.wander_pos = guy.pos_abs() + tripoint( -2, 0, 0 );
        guy.path.push_back( here.get_bub( tripoint_abs_ms( 55, 50, 0 ) ) );

        talk_function::return_to_camp_duties( guy );
        CHECK_FALSE( guy.chair_pos.has_value() );
        CHECK_FALSE( guy.wander_pos.has_value() );
        CHECK( guy.path.empty() );
    }
    SECTION( "transitions clear stale committed goal" ) {
        talk_function::assign_guard( guy );
        guy.set_committed_goal_for_test( "hold_position" );
        talk_function::return_to_camp_duties( guy );
        CHECK( guy.get_committed_goal().empty() );

        talk_function::assign_guard( guy );
        CHECK( guy.get_committed_goal().empty() );
    }
}

TEST_CASE( "on_load_migrates_legacy_camp_npcs", "[npc][camp]" )
{
    clear_map_without_vision();
    clear_avatar();
    map &here = get_map();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );

    SECTION( "GUARD_ALLY + assigned_camp migrates to CAMP_RESIDENT" ) {
        guy.set_mission( NPC_MISSION_GUARD_ALLY );
        guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
        guy.chatbin.first_topic = "TALK_FRIEND_GUARD";
        guy.set_guard_pos( guy.pos_abs() );
        guy.on_load( &here );
        CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK_FALSE( guy.get_guard_post().has_value() );
        CHECK( guy.assigned_camp.has_value() );
    }
    SECTION( "migration clears stale movement state" ) {
        guy.set_mission( NPC_MISSION_GUARD_ALLY );
        guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
        guy.set_guard_pos( guy.pos_abs() );
        guy.goal = project_to<coords::omt>( guy.pos_abs() + tripoint( 10 * SEEX, 0, 0 ) );
        guy.omt_path.push_back( guy.goal );
        guy.path.push_back( here.get_bub( tripoint_abs_ms( 55, 50, 0 ) ) );
        guy.set_committed_goal_for_test( "return_to_guard_pos" );
        guy.on_load( &here );
        CHECK( guy.mission == NPC_MISSION_CAMP_RESIDENT );
        CHECK( guy.goal == npc::no_goal_point );
        CHECK( guy.omt_path.empty() );
        CHECK( guy.path.empty() );
        CHECK( guy.get_committed_goal().empty() );
    }
    SECTION( "migration fixes previous_mission for active workers" ) {
        guy.set_mission( NPC_MISSION_ACTIVITY );
        guy.previous_mission = NPC_MISSION_GUARD_ALLY;
        guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
        guy.chatbin.first_topic = "TALK_FRIEND_GUARD";
        guy.set_guard_pos( guy.pos_abs() );
        guy.on_load( &here );
        CHECK( guy.mission == NPC_MISSION_ACTIVITY );
        CHECK( guy.previous_mission == NPC_MISSION_CAMP_RESIDENT );
    }
    SECTION( "GUARD_ALLY without assigned_camp does not migrate" ) {
        guy.set_mission( NPC_MISSION_GUARD_ALLY );
        guy.assigned_camp = std::nullopt;
        guy.set_guard_pos( guy.pos_abs() );
        guy.on_load( &here );
        CHECK( guy.mission == NPC_MISSION_GUARD_ALLY );
    }
    SECTION( "explicit camp guard survives serialization and load" ) {
        guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
        guy.set_mission( NPC_MISSION_CAMP_RESIDENT );
        talk_function::assign_guard( guy );
        const auto post = guy.get_guard_post();
        REQUIRE( post.has_value() );

        std::ostringstream out;
        JsonOut jout( out );
        guy.serialize( jout );
        JsonValue saved = json_loader::from_string( out.str() );
        npc loaded;
        loaded.deserialize( saved.get_object() );
        loaded.on_load( &here );
        CHECK( loaded.mission == NPC_MISSION_GUARD_ALLY );
        CHECK( loaded.assigned_camp == guy.assigned_camp );
        CHECK( loaded.get_guard_post() == post );
    }
    SECTION( "interrupted explicit camp guard keeps previous mission and post" ) {
        guy.assigned_camp = project_to<coords::omt>( guy.pos_abs() );
        guy.set_mission( NPC_MISSION_CAMP_RESIDENT );
        talk_function::assign_guard( guy );
        const auto post = guy.get_guard_post();
        REQUIRE( post.has_value() );
        guy.set_mission( NPC_MISSION_ACTIVITY );
        std::ostringstream out;
        JsonOut jout( out );
        guy.serialize( jout );
        JsonValue saved = json_loader::from_string( out.str() );
        npc loaded;
        loaded.deserialize( saved.get_object() );
        loaded.on_load( &here );
        CHECK( loaded.mission == NPC_MISSION_ACTIVITY );
        CHECK( loaded.previous_mission == NPC_MISSION_GUARD_ALLY );
        CHECK( loaded.get_guard_post() == post );
    }
}

// NPC infinite loop when trying to forage/harvest terrain it can't interact with.
TEST_CASE( "npc_no_infinite_loop_foraging", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 10, 10, 0 } );
    get_weather().forced_temperature = 20_C;

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );

    // Extreme hunger bypasses the one_in(3) gate, deterministically tries to forage.
    guy.set_hunger( 300 );
    guy.set_thirst( 100 );
    guy.set_stored_kcal( 1000 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;

    // Helper: run the NPC turn loop from do_turn.cpp, return true if it loops.
    const auto npc_loops = [&]() {
        guy.set_moves( 100 );
        int turns = 0;
        int real_count = 0;
        const int count_limit = std::max( 10, guy.get_moves() / 64 );
        while( !guy.is_dead() && !guy.in_sleep_state() &&
               guy.get_moves() > 0 && turns < 10 ) {
            const int moves = guy.get_moves();
            guy.move();
            if( moves == guy.get_moves() ) {
                real_count++;
                if( real_count > count_limit ) {
                    turns++;
                }
            }
        }
        return turns >= 10;
    };

    SECTION( "underbrush with items on it" ) {
        set_time_to_day();
        here.ter_set( adj, ter_t_underbrush );
        here.add_item_or_charges( adj, item( itype_2x4 ) );
        here.build_map_cache( 0 );

        CHECK_FALSE( npc_loops() );
        CHECK_FALSE( guy.has_effect( effect_npc_suspend ) );
    }

    SECTION( "harvestable tree - query_pick rejects non-avatar" ) {
        // Autumn so the apple tree has a harvest entry.
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
        here.ter_set( adj, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );

        CHECK_FALSE( npc_loops() );
        CHECK_FALSE( guy.has_effect( effect_npc_suspend ) );
    }

    SECTION( "NO_NPC_FOOD NPC with stale hunger does not loop" ) {
        override_option no_food( "NO_NPC_FOOD", "true" );
        REQUIRE_FALSE( guy.needs_food() );

        // Stale hunger/thirst values that would trigger food-seeking
        // if the needs_food() guards were missing.
        guy.set_hunger( 300 );
        guy.set_thirst( 100 );
        guy.set_stored_kcal( 1000 );
        guy.i_add( item( itype_sandwich_cheese_grilled ) );

        set_time_to_day();
        here.build_map_cache( 0 );

        CHECK_FALSE( npc_loops() );
    }

    SECTION( "forage activity completes without backlog flooding" ) {
        set_time_to_day();
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );

        // Run several game turns. Each turn the BT may try to override the
        // forage activity with follow_player. The activity should complete
        // without endlessly re-assigning and flooding the backlog.
        for( int turn = 0; turn < 20; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.backlog.size() < 10 );
    }
}

// BT should commit to eat_food when the NPC has a caloric deficit and food
// is obtainable nearby, even when short-term hunger is low.
TEST_CASE( "npc_bt_commits_to_food_when_starving", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 10, 10, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );

    // Follower NPC so the BT considers follow_player.
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    REQUIRE( guy.is_player_ally() );

    // Caloric deficit but NOT short-term hungry (reproduces the save scenario).
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    here.ter_set( adj, ter_t_underbrush );
    here.build_map_cache( 0 );

    // Run several turns. The NPC should commit to eating (forage) and not
    // oscillate between eat_food and follow_player every other turn.
    int forage_turns = 0;
    int follow_turns = 0;
    for( int turn = 0; turn < 10; ++turn ) {
        guy.set_moves( 100 );
        guy.move();
        if( guy.activity.id() == ACT_FORAGE ) {
            forage_turns++;
        }
        const std::string &goal = guy.get_committed_goal();
        if( goal == "follow_player" ) {
            follow_turns++;
        }
    }

    // NPC should spend most turns foraging, not following.
    CHECK( forage_turns > follow_turns );
}

// When an NPC is committed to eat_food but all nearby food sources are gone,
// the commitment should clear so other goals (follow, goto) can proceed.
TEST_CASE( "npc_eat_food_commitment_clears_when_unobtainable", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 10, 10, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );

    // Caloric deficit but no food anywhere.
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );

    map &here = get_map();
    here.build_map_cache( 0 );

    // Force commitment to eat_food.
    guy.set_committed_goal_for_test( "eat_food" );

    // Run a few turns. With no food obtainable, the commitment should clear
    // and the NPC should fall through to another goal (follow, etc.).
    for( int turn = 0; turn < 5; ++turn ) {
        guy.set_moves( 100 );
        guy.move();
    }
    CHECK( guy.get_committed_goal() != "eat_food" );
}

// Executor-level tests for eat_food goal: sticky targets, progress tracking,
// retargeting, and interaction with follow_player.
TEST_CASE( "npc_food_executor_contract", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    // Low enough for calorie deficit and needs_food_badly, high enough to
    // survive the test without starving to death.
    guy.set_stored_kcal( 20000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );

    map &here = get_map();

    SECTION( "two equal targets: NPC pursues one, not alternating" ) {
        const tripoint_bub_ms east = guy.pos_bub() + tripoint( 3, 0, 0 );
        const tripoint_bub_ms west = guy.pos_bub() + tripoint( -3, 0, 0 );
        here.ter_set( east, ter_t_underbrush );
        here.ter_set( west, ter_t_underbrush );
        here.build_map_cache( 0 );
        guy.set_committed_goal_for_test( "eat_food" );

        int east_moves = 0;
        int west_moves = 0;
        tripoint_bub_ms prev = guy.pos_bub();
        for( int turn = 0; turn < 6; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
            const tripoint_bub_ms cur = guy.pos_bub();
            if( cur.x() > prev.x() ) {
                east_moves++;
            } else if( cur.x() < prev.x() ) {
                west_moves++;
            }
            prev = cur;
        }
        // NPC should consistently move in one direction, not both.
        CHECK( ( east_moves == 0 || west_moves == 0 ) );
        // And should have actually moved toward a target.
        CHECK( ( east_moves + west_moves ) > 0 );
    }

    SECTION( "zero progress for N turns clears or retargets" ) {
        // Surround an apple tree with walls so it's visible but unreachable.
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
        const tripoint_bub_ms tree = guy.pos_bub() + tripoint( 2, 0, 0 );
        for( const point &d : {
                 point::north, point::south, point::east, point::west,
                 point::north_west, point::north_east, point::south_west, point::south_east, point::zero
             } ) {
            if( d != point::zero ) {
                here.ter_set( tree + d, ter_t_concrete_wall );
            }
        }
        here.ter_set( tree, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( tree ) );

        guy.set_committed_goal_for_test( "eat_food" );
        for( int turn = 0; turn < 15; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( guy.get_committed_goal() != "eat_food" );
    }

    SECTION( "target becomes invalid mid-plan triggers retarget" ) {
        const tripoint_bub_ms bush = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bush, ter_t_underbrush );
        here.build_map_cache( 0 );
        guy.set_committed_goal_for_test( "eat_food" );

        // Let NPC start pursuing but not reach the bush yet.
        for( int turn = 0; turn < 2; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
        }
        REQUIRE_FALSE( guy.activity );

        // Remove the target mid-plan.
        here.ter_set( bush, ter_t_floor );
        here.build_map_cache( 0 );

        // Place a new target within scan range of the NPC's current position,
        // away from the player path (player is south at y=55).
        const tripoint_bub_ms bush2 = guy.pos_bub() + tripoint( 0, -3, 0 );
        here.ter_set( bush2, ter_t_underbrush );
        here.build_map_cache( 0 );

        // NPC should retarget toward bush2 and eventually forage it.
        for( int turn = 0; turn < 10; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
        }
        CHECK( rl_dist( guy.pos_bub(), bush2 ) <= 1 );
        CHECK( ( guy.get_committed_goal() == "eat_food" ||
                 guy.activity.id() == ACT_FORAGE ) );
    }

    SECTION( "follow does not regress distance to food target" ) {
        const tripoint_bub_ms bush = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bush, ter_t_underbrush );
        here.build_map_cache( 0 );
        guy.set_committed_goal_for_test( "eat_food" );

        // Net progress: no turn should increase distance to food,
        // and at least one turn should decrease it.
        int progress_turns = 0;
        int regress_turns = 0;
        int prev_dist = rl_dist( guy.pos_bub(), bush );
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
            const int cur_dist = rl_dist( guy.pos_bub(), bush );
            if( cur_dist < prev_dist ) {
                progress_turns++;
            } else if( cur_dist > prev_dist ) {
                regress_turns++;
            }
            prev_dist = cur_dist;
        }
        CHECK( regress_turns == 0 );
        CHECK( progress_turns > 0 );
    }

    SECTION( "closer food mid-approach does not dither the plan" ) {
        // NPC starts pursuing a distant bush.
        const tripoint_bub_ms far_bush = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.ter_set( far_bush, ter_t_underbrush );
        here.build_map_cache( 0 );
        guy.set_committed_goal_for_test( "eat_food" );

        // Let NPC start moving east toward far_bush.
        for( int turn = 0; turn < 2; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
        }
        REQUIRE( guy.pos_bub().x() > 50 );

        // Drop a closer bush to the north (off the current path).
        const tripoint_bub_ms near_bush = guy.pos_bub() + tripoint( 0, -2, 0 );
        here.ter_set( near_bush, ter_t_underbrush );
        here.build_map_cache( 0 );

        // NPC should keep pursuing the original target, not switch.
        tripoint_bub_ms prev = guy.pos_bub();
        int east_moves = 0;
        int north_moves = 0;
        for( int turn = 0; turn < 4; ++turn ) {
            guy.set_moves( 100 );
            guy.move();
            const tripoint_bub_ms cur = guy.pos_bub();
            if( cur.x() > prev.x() ) {
                east_moves++;
            }
            if( cur.y() < prev.y() ) {
                north_moves++;
            }
            prev = cur;
        }
        // Should keep going east toward original target, not veer north.
        CHECK( east_moves > north_moves );
    }

    SECTION( "eat_food executor skips pure-drink items" ) {
        // NPC is thirsty, so water would normally score in the legacy path.
        guy.set_thirst( 100 );

        // Water in inventory and on adjacent ground.
        guy.i_add( item( itype_water_clean ) );
        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.add_item( adj, item( itype_water_clean ) );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        // Pure drinks don't satisfy eat_food; no food exists, so impossible.
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "danger gate defers plan without killing it" ) {
        const tripoint_bub_ms bush = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( bush, ter_t_underbrush );
        here.build_map_cache( 0 );

        // Low danger: executor acquires target and moves toward it.
        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        REQUIRE( result == npc::need_result::progressed );
        REQUIRE( guy.get_food_plan().active() );

        // High danger: movement is deferred, plan stays alive.
        guy.set_ai_danger( NPC_DANGER_VERY_LOW + 1 );
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "eat_food" );
        CHECK( result == npc::need_result::deferred );
        CHECK( guy.get_food_plan().active() );

        // Low danger again: executor resumes progress.
        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "eat_food" );
        CHECK( result == npc::need_result::progressed );
    }

    SECTION( "harvestable plan invalidated when terrain loses food yields" ) {
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
        const tripoint_bub_ms tree_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( tree_pos, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( tree_pos ) );

        // Executor acquires a harvestable food target.
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        REQUIRE( result == npc::need_result::progressed );
        REQUIRE( guy.get_food_plan().active() );
        using need_source = npc_short_term_cache::need_source;
        REQUIRE( guy.get_food_plan().source_kind == need_source::harvestable );

        // Change terrain to non-food harvestable (dead tree = sticks only).
        here.ter_set( tree_pos, ter_t_tree_dead );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( tree_pos ) );

        // Executor should invalidate the stale plan; no other food, so impossible.
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "eat_food" );
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "closer unreachable target skipped for farther reachable one" ) {
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
        // no obligation: a trip is judged on its destination alone, so a walled-in target is
        // planned and times out
        guy.set_fac( faction_tacoma_commune );
        guy.set_attitude( NPCATT_NULL );
        REQUIRE_FALSE( guy.obligation_reach() );
        using need_source = npc_short_term_cache::need_source;

        // Close tree behind glass (visible through glass, but impassable
        // without bashing, and executor should not bash for normal food).
        const tripoint_bub_ms close = guy.pos_bub() + tripoint( 2, 0, 0 );
        for( const point &d : {
                 point::north, point::south, point::east, point::west,
                 point::north_west, point::north_east, point::south_west, point::south_east
             } ) {
            here.ter_set( close + d, ter_t_wall_glass );
        }
        here.ter_set( close, ter_t_tree_apple );

        // Far tree in the open (reachable).
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 0, -5, 0 );
        here.ter_set( distant, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( close ) );
        REQUIRE( here.is_harvestable( distant ) );

        // The close tree must be the first candidate (closer = higher score).
        auto cands = guy.find_food_candidates();
        REQUIRE( cands.size() >= 2 );
        REQUIRE( cands.front().target == here.get_abs( close ) );

        // Drive the executor directly. The close tree should produce
        // no progress (no-bash policy for non-critical food) and time out.
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            guy.execute_need_goal( "eat_food" );
        }
        REQUIRE( guy.get_food_plan().last_result == npc::need_result::impossible );

        // Next call should skip the failed close tree and target the far one.
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        CHECK( guy.get_food_plan().active() );
        CHECK( guy.get_food_plan().target == here.get_abs( distant ) );
        CHECK( guy.get_food_plan().source_kind == need_source::harvestable );
        CHECK( result == npc::need_result::progressed );
    }

    SECTION( "failed target becomes reachable after generation reset" ) {
        calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
        // no obligation: a trip is judged on its destination alone, so a walled-in target is
        // planned and times out
        guy.set_fac( faction_tacoma_commune );
        guy.set_attitude( NPCATT_NULL );
        REQUIRE_FALSE( guy.obligation_reach() );

        // Single tree behind glass (visible, unreachable without bashing).
        const tripoint_bub_ms tree = guy.pos_bub() + tripoint( 2, 0, 0 );
        for( const point &d : {
                 point::north, point::south, point::east, point::west,
                 point::north_west, point::north_east, point::south_west, point::south_east
             } ) {
            here.ter_set( tree + d, ter_t_wall_glass );
        }
        here.ter_set( tree, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( tree ) );

        // Exhaust the target: 5 turns of no-progress, then impossible.
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            guy.execute_need_goal( "eat_food" );
        }
        REQUIRE( guy.get_food_plan().last_result == npc::need_result::impossible );

        // Next call: only candidate is in the failed set, so the
        // generation resets and returns impossible with a clean slate.
        guy.set_moves( 100 );
        guy.execute_need_goal( "eat_food" );
        REQUIRE( guy.get_food_plan().last_result == npc::need_result::impossible );

        // Remove the glass walls so the tree becomes reachable.
        for( const point &d : {
                 point::north, point::south, point::east, point::west,
                 point::north_west, point::north_east, point::south_west, point::south_east
             } ) {
            here.ter_set( tree + d, ter_t_floor );
        }
        here.build_map_cache( 0 );

        // The executor should now acquire the formerly-failed tree
        // and make progress toward it.
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        CHECK( guy.get_food_plan().active() );
        CHECK( guy.get_food_plan().target == here.get_abs( tree ) );
        CHECK( result == npc::need_result::progressed );
    }

    SECTION( "pickup disabled ally eats adjacent ground food" ) {
        guy.rules.clear_flag( ally_rule::allow_pick_up );

        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        here.build_map_cache( 0 );

        const int kcal_before = guy.get_stored_kcal();
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        // starts eating adjacent food instead of returning impossible
        CHECK( result == npc::need_result::progressed );
        finish_meal( guy );
        CHECK( guy.get_stored_kcal() + guy.stomach.get_calories() > kcal_before );
    }
}

TEST_CASE( "npc_eats_the_food_it_forages", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 52, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.clear_flag( ally_rule::allow_pick_up );
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );
    REQUIRE( guy.has_calorie_deficit() );

    // Apple tree in autumn: always drops 2-5 apples, no RNG gating.
    calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;
    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    here.ter_set( adj, ter_t_tree_apple );
    here.build_map_cache( 0 );
    REQUIRE( here.is_harvestable( adj ) );
    REQUIRE_FALSE( guy.find_nearby_harvestable( true ).empty() );

    // harvest, then a timed meal of what it picked
    const int kcal_before = guy.get_stored_kcal();
    for( int turn = 0; turn < 300 &&
         guy.get_stored_kcal() + guy.stomach.get_calories() <= kcal_before; ++turn ) {
        guy.set_moves( 100 );
        guy.move();
    }

    // The NPC should have consumed at least some harvested food.
    CHECK( guy.get_stored_kcal() + guy.stomach.get_calories() > kcal_before );
}

// harvest is kept for free; eating it costs its consume time through the meal activity
TEST_CASE( "npc_harvest_is_free_and_its_meal_takes_consume_time", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 52, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( 300 );
    guy.set_thirst( 0 );
    REQUIRE( guy.has_calorie_deficit() );

    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.set_committed_goal_for_test( "eat_food" );
    guy.set_moves( 200 );
    iexamine_helper::handle_harvest( guy, itype_sandwich_cheese_grilled, false );
    REQUIRE( guy.amount_of( itype_sandwich_cheese_grilled ) == 1 );
    CHECK( guy.get_moves() == 200 );

    REQUIRE( guy.execute_need_goal( "eat_food" ) == npc::need_result::progressed );
    REQUIRE( guy.activity.id() == ACT_CONSUME );
    CHECK( guy.activity.moves_total ==
           to_moves<int>( guy.get_consume_time( item( itype_sandwich_cheese_grilled ) ) ) );
}

// can_obtain_food should distinguish food-yielding terrain from non-food.
TEST_CASE( "npc_can_obtain_food_filters_harvests", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    set_time_to_day();
    calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_stored_kcal( 1000 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    behavior::character_oracle_t oracle( &guy );

    SECTION( "underbrush yields seasonal food" ) {
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
    }

    SECTION( "apple tree in autumn yields food" ) {
        here.ter_set( adj, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
    }

    SECTION( "walnut tree in autumn yields food" ) {
        here.ter_set( adj, ter_t_tree_walnut );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
    }

    SECTION( "dead tree (sticks only) is not food" ) {
        here.ter_set( adj, ter_t_tree_dead );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::failure );
    }

    SECTION( "birch tree (bark only) is not food" ) {
        here.ter_set( adj, ter_t_tree_birch );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::failure );
    }

    SECTION( "pine tree (boughs/resin) is not food" ) {
        here.ter_set( adj, ter_t_tree_pine );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::failure );
    }

    SECTION( "no harvestable terrain nearby" ) {
        here.build_map_cache( 0 );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::failure );
    }

    SECTION( "follower takes only the harvest its reach allows" ) {
        clear_avatar();
        get_avatar().setpos( here, guy.pos_bub() + tripoint::north );
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        guy.rules.set_flag( ally_rule::follow_close );
        REQUIRE( guy.is_walking_with() );
        // hungry enough to eat, not to leave the leader for it
        guy.set_stored_kcal( guy.get_healthy_kcal() * 7 / 10 );
        guy.stomach.empty();
        guy.guts.empty();
        WHEN( "tree stands beside it" ) {
            here.ter_set( adj, ter_t_tree_apple );
            here.build_map_cache( 0 );
            THEN( "it may harvest" ) {
                CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
            }
        }
        WHEN( "tree stands past the follow spacing" ) {
            const tripoint_bub_ms far_pos = guy.pos_bub() + tripoint( 6, 0, 0 );
            here.ter_set( far_pos, ter_t_tree_apple );
            here.build_map_cache( 0 );
            REQUIRE( here.is_harvestable( far_pos ) );
            REQUIRE_FALSE( guy.obligation_reach()->contains( here.get_abs( far_pos ) ) );
            THEN( "it may not" ) {
                CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::failure );
            }
        }
    }
}

// can_obtain_food should recognize camp food the same way can_obtain_water
// recognizes camp water, so the BT commits eat_food when camp food is the
// only available source.
TEST_CASE( "npc_can_obtain_food_camp_fallback", "[npc][needs][forage][camp]" )
{
    clear_avatar();
    clear_map_without_vision();
    get_player_character().camps.clear();
    map &m = get_map();

    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    const tripoint_abs_ms zone_loc = m.get_abs( mid );
    REQUIRE( m.inbounds( zone_loc ) );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_FOOD, your_fac, {}, "food" );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_STORAGE, your_fac, {}, "storage" );
    faction *camp_faction = get_player_character().get_faction();
    const tripoint_abs_omt this_omt = project_to<coords::omt>( zone_loc );
    m.add_camp( this_omt, "faction_camp" );
    std::optional<basecamp *> bcp = overmap_buffer.find_camp( this_omt.xy() );
    REQUIRE( !!bcp );
    basecamp *test_camp = *bcp;
    test_camp->define_camp( this_omt, "faction_base_bare_bones_NPC_camp_0", false );
    test_camp->set_owner( your_fac );

    // Stock the camp larder.
    camp_faction->empty_food_supply();
    camp_faction->debug_food_supply().emplace_back( calendar::turn_zero, nutrients{} );
    camp_faction->debug_food_supply().back().second.calories = 500 * 1000;
    REQUIRE( camp_faction->food_supply().kcal() >= 500 );

    npc &guy = spawn_npc( mid.xy(), "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );
    m.build_map_cache( 0 );

    // Camp food is now in the candidate layer, so candidates are non-empty.
    auto cands = guy.find_food_candidates();
    REQUIRE_FALSE( cands.empty() );
    bool has_camp_source = false;
    for( const npc_short_term_cache::need_candidate &c : cands ) {
        if( c.source_kind == npc::need_source::camp_food ) {
            has_camp_source = true;
        }
    }
    REQUIRE( has_camp_source );

    SECTION( "can_obtain_food returns running via unified candidate layer" ) {
        behavior::character_oracle_t oracle( &guy );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
    }

    SECTION( "BT commits eat_food when camp food is the only source" ) {
        get_weather().forced_temperature = 20_C;
        set_time_to_day();
        get_player_character().setpos( get_map(), mid );
        guy.set_attitude( NPCATT_FOLLOW );
        // stored_kcal=1000 triggers needs_food_badly in the BT.
        REQUIRE( guy.has_calorie_deficit() );

        // Let the BT pick a goal naturally.
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "eat_food" );
    }

    SECTION( "execute_eat_food succeeds from camp food" ) {
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        // camp meal runs as an activity; larder pays when it ends
        CHECK( result == npc::need_result::progressed );
        finish_meal( guy );
        CHECK( camp_faction->food_supply().kcal() < 500 );
    }

    SECTION( "saprophage refuses camp meal and eats rotten food it carries" ) {
        guy.set_mutation( trait_SAPROPHAGE );
        guy.set_hunger( 300 );
        guy.stomach.empty();
        guy.guts.empty();
        item rotten_meat( itype_meat_cooked );
        rotten_meat.set_relative_rot( 1.01 );
        guy.i_add( rotten_meat );
        REQUIRE( guy.has_amount( itype_meat_cooked, 1 ) );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "eat_food" );
        CHECK( result == npc::need_result::progressed );
        finish_meal( guy );
        CHECK_FALSE( guy.has_amount( itype_meat_cooked, 1 ) );
        CHECK( guy.stomach.get_calories() > 0 );
        CHECK( camp_faction->food_supply().kcal() == 500 );
    }

    SECTION( "saprophage turned down at camp doesn't ask again on the next turns" ) {
        guy.set_mutation( trait_SAPROPHAGE );
        guy.set_hunger( 300 );
        guy.stomach.empty();
        guy.guts.empty();
        item rotten_meat( itype_meat_cooked );
        rotten_meat.set_relative_rot( 1.01 );
        guy.i_add( rotten_meat );
        Messages::clear_messages();
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            if( guy.is_eating() ) {
                guy.activity.do_turn( guy );
            } else {
                guy.execute_need_goal( "eat_food" );
            }
            calendar::turn += 1_turns;
        }
        if( guy.is_eating() ) {
            finish_meal( guy );
        }
        int refusals = 0;
        for( const std::pair<std::string, std::string> &msg : Messages::recent_messages( 0 ) ) {
            if( msg.second.find( "spits it out" ) != std::string::npos ) {
                ++refusals;
            }
        }
        // meal its diet refuses is never served
        CHECK( refusals == 0 );
        CHECK_FALSE( guy.has_amount( itype_meat_cooked, 1 ) );
        CHECK( guy.stomach.get_calories() > 0 );
        CHECK( camp_faction->food_supply().kcal() == 500 );
    }
}

// Candidate query layer tests: verify find_food_candidates / find_water_candidates
// match the policy checks that predicates and executors share.
TEST_CASE( "npc_find_food_candidates", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    calendar::turn = calendar::turn_zero + 2 * calendar::season_length() + 12_hours;

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 300 );
    guy.set_thirst( 100 );
    guy.set_stored_kcal( 1000 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    REQUIRE_FALSE( guy.is_player_ally() );

    using need_source = npc_short_term_cache::need_source;

    SECTION( "ground food item yields ground_item candidate" ) {
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_food_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::ground_item );
        CHECK( cands.front().target == here.get_abs( adj ) );
    }

    SECTION( "harvestable terrain yields harvestable candidate" ) {
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        auto cands = guy.find_food_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::harvestable );
    }

    SECTION( "non-food harvestable excluded" ) {
        here.ter_set( adj, ter_t_tree_dead );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( adj ) );
        CHECK( guy.find_food_candidates().empty() );
    }

    SECTION( "drink-only item excluded (no calories)" ) {
        item water_item( itype_water_clean );
        REQUIRE( water_item.is_food() );
        REQUIRE( water_item.get_comestible() );
        REQUIRE_FALSE( water_item.get_comestible()->has_calories() );
        here.add_item_or_charges( adj, water_item );
        here.build_map_cache( 0 );
        CHECK( guy.find_food_candidates().empty() );
    }

    SECTION( "ally without allow_pick_up still finds ground items for consumption" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_food_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::ground_item );
    }

    SECTION( "ally without allow_pick_up still finds harvestable" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.ter_set( adj, ter_t_underbrush );
        here.build_map_cache( 0 );
        auto cands = guy.find_food_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::harvestable );
    }

    SECTION( "NO_NPC_PICKUP zone blocks ground items" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        const tripoint_abs_ms abs_adj = here.get_abs( adj );
        mapgen_place_zone( abs_adj, abs_adj, zone_type_NO_NPC_PICKUP,
                           faction_your_followers, {}, "no_pickup" );
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        here.build_map_cache( 0 );
        CHECK( guy.find_food_candidates().empty() );
    }

    SECTION( "can_obtain_food predicate sees ground food" ) {
        here.add_item_or_charges( adj, item( itype_sandwich_cheese_grilled ) );
        here.build_map_cache( 0 );
        behavior::character_oracle_t oracle( &guy );
        CHECK( oracle.can_obtain_food( "" ) == behavior::status_t::running );
    }

    SECTION( "empty map yields no candidates" ) {
        here.build_map_cache( 0 );
        CHECK( guy.find_food_candidates().empty() );
    }
}

TEST_CASE( "npc_find_water_candidates", "[npc][needs][water]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_hunger( 100 );
    guy.set_thirst( 600 );
    guy.set_stored_kcal( 5000 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    REQUIRE_FALSE( guy.is_player_ally() );

    using need_source = npc_short_term_cache::need_source;

    SECTION( "water terrain yields water_terrain candidate" ) {
        here.ter_set( adj, ter_t_water_sh );
        here.build_map_cache( 0 );
        auto cands = guy.find_water_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::water_terrain );
        CHECK( cands.front().target == here.get_abs( adj ) );
    }

    SECTION( "ground drink item yields ground_item candidate" ) {
        // Orange has quench > 0 and is a solid item that persists on
        // bare ground. Liquids (water_clean) may not, so use a food
        // item that also hydrates.
        here.add_item_or_charges( adj, item( itype_orange ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_water_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::ground_item );
    }

    SECTION( "salt water excluded" ) {
        here.ter_set( adj, ter_t_swater_sh );
        here.build_map_cache( 0 );
        CHECK( guy.find_water_candidates().empty() );
    }

    SECTION( "food with no quench excluded" ) {
        item food( itype_crackers );
        REQUIRE( food.is_food() );
        REQUIRE( food.get_comestible()->quench <= 0 );
        here.add_item_or_charges( adj, food );
        here.build_map_cache( 0 );
        CHECK( guy.find_water_candidates().empty() );
    }

    SECTION( "ally without allow_pick_up finds both ground drinks and water terrain" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.add_item_or_charges( adj, item( itype_orange ) );
        tripoint_bub_ms adj2 = guy.pos_bub() + point::west;
        here.ter_set( adj2, ter_t_water_sh );
        here.build_map_cache( 0 );
        auto cands = guy.find_water_candidates();
        REQUIRE_FALSE( cands.empty() );
        // Should find both ground drinks and water terrain now.
        bool has_ground = false;
        bool has_terrain = false;
        for( const npc_short_term_cache::need_candidate &c : cands ) {
            if( c.source_kind == need_source::ground_item ) {
                has_ground = true;
            } else if( c.source_kind == need_source::water_terrain ) {
                has_terrain = true;
            }
        }
        CHECK( has_ground );
        CHECK( has_terrain );
    }

    SECTION( "can_obtain_water predicate sees ground drink items" ) {
        here.add_item_or_charges( adj, item( itype_orange ) );
        here.build_map_cache( 0 );
        behavior::character_oracle_t oracle( &guy );
        CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::running );
    }

    SECTION( "empty map yields no candidates" ) {
        here.build_map_cache( 0 );
        CHECK( guy.find_water_candidates().empty() );
    }
}

// Executor-level tests for drink_water goal: water terrain sources,
// inventory drinks, drink-only filtering, sticky targets, progress tracking.
TEST_CASE( "npc_water_executor_contract", "[npc][needs][water]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 600 );

    map &here = get_map();
    // close enough that all sources below are inside the follower's spacing
    get_player_character().setpos( here, guy.pos_bub() + tripoint( 2, 2, 0 ) );

    SECTION( "walks to water terrain and drinks" ) {
        const tripoint_bub_ms water = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( water, ter_t_water_sh );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "drink_water" );
        REQUIRE( result == npc::need_result::progressed );
        REQUIRE( guy.get_water_plan().active() );
        using need_source = npc_short_term_cache::need_source;
        CHECK( guy.get_water_plan().source_kind == need_source::water_terrain );
    }

    SECTION( "drinks adjacent water terrain immediately" ) {
        const tripoint_bub_ms water = guy.pos_bub() + point::east;
        here.ter_set( water, ter_t_water_sh );
        here.build_map_cache( 0 );

        const int thirst_before = guy.get_thirst();
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "drink_water" );
        CHECK( result == npc::need_result::satisfied );
        CHECK( guy.get_thirst() < thirst_before );
    }

    SECTION( "drink_water executor skips pure-food items" ) {
        // Crackers in inventory (nutrition only, negative quench).
        guy.i_add( item( itype_crackers ) );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "drink_water" );
        // No water source exists; crackers don't count.
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "no water anywhere returns impossible" ) {
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "drink_water" );
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "water plan sticks to original target" ) {
        const tripoint_bub_ms east_water = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( east_water, ter_t_water_sh );
        here.build_map_cache( 0 );

        // Acquire target.
        guy.set_moves( 100 );
        guy.execute_need_goal( "drink_water" );
        REQUIRE( guy.get_water_plan().active() );

        // Add closer water to the north.
        const tripoint_bub_ms north_water = guy.pos_bub() + tripoint( 0, -2, 0 );
        here.ter_set( north_water, ter_t_water_sh );
        here.build_map_cache( 0 );
        // both sources are allowed, so only plan stickiness decides
        const std::vector<npc::need_candidate> candidates = guy.find_water_candidates();
        REQUIRE( candidates.size() >= 2 );
        for( const npc::need_candidate &c : candidates ) {
            CAPTURE( c.target );
            REQUIRE( guy.need_view( npc::need_goal_id::drink_water,
                                    guy.water_option_cost( c ) ).eligible() );
        }

        // NPC should keep pursuing original target.
        tripoint_bub_ms prev = guy.pos_bub();
        int east_moves = 0;
        int north_moves = 0;
        for( int turn = 0; turn < 3; ++turn ) {
            guy.set_moves( 100 );
            guy.execute_need_goal( "drink_water" );
            const tripoint_bub_ms cur = guy.pos_bub();
            if( cur.x() > prev.x() ) {
                east_moves++;
            }
            if( cur.y() < prev.y() ) {
                north_moves++;
            }
            prev = cur;
        }
        CHECK( east_moves > north_moves );
    }

    SECTION( "danger gate defers without killing plan" ) {
        const tripoint_bub_ms water = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( water, ter_t_water_sh );
        here.build_map_cache( 0 );

        // Low danger: acquire target.
        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "drink_water" );
        REQUIRE( result == npc::need_result::progressed );

        // High danger: deferred.
        guy.set_ai_danger( NPC_DANGER_VERY_LOW + 1 );
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "drink_water" );
        CHECK( result == npc::need_result::deferred );
        CHECK( guy.get_water_plan().active() );

        // Low danger: resumes.
        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "drink_water" );
        CHECK( result == npc::need_result::progressed );
    }
}

TEST_CASE( "npc_find_temperature_candidates", "[npc][needs][temperature]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    using need_source = npc_short_term_cache::need_source;

    SECTION( "ground clothing yields ground_clothing candidate" ) {
        here.add_item_or_charges( adj, item( itype_sweater ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_temperature_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.back().source_kind == need_source::ground_clothing );
    }

    SECTION( "indoor tile yields shelter candidate" ) {
        here.ter_set( adj, ter_t_floor );
        here.build_map_cache( 0 );
        auto cands = guy.find_temperature_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::shelter );
    }

    SECTION( "nearby clothing outranks distant shelter" ) {
        // Clothing at distance 1 (warmth ~30), shelter at distance 3 (score -3).
        here.add_item_or_charges( adj, item( itype_sweater ) );
        tripoint_bub_ms distant = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );
        auto cands = guy.find_temperature_candidates();
        REQUIRE( cands.size() >= 2 );
        CHECK( cands.front().source_kind == need_source::ground_clothing );
    }

    SECTION( "no sources yields empty" ) {
        here.build_map_cache( 0 );
        CHECK( guy.find_temperature_candidates().empty() );
    }

    SECTION( "already indoors: no shelter candidates but clothing still found" ) {
        // Standing on indoor tile: find_nearby_shelters returns empty.
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_temperature_candidates();
        REQUIRE_FALSE( cands.empty() );
        for( const npc_short_term_cache::need_candidate &c : cands ) {
            CHECK( c.source_kind == need_source::ground_clothing );
        }
    }

    SECTION( "ally without allow_pick_up still finds ground clothing" ) {
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        REQUIRE( guy.is_player_ally() );
        guy.rules.clear_flag( ally_rule::allow_pick_up );
        here.add_item_or_charges( adj, item( itype_sweater ) );
        here.build_map_cache( 0 );
        auto cands = guy.find_temperature_candidates();
        REQUIRE_FALSE( cands.empty() );
        CHECK( cands.front().source_kind == need_source::ground_clothing );
    }
}

TEST_CASE( "npc_temperature_executor_contract", "[npc][needs][temperature]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.rules.set_flag( ally_rule::allow_pick_up );

    map &here = get_map();
    using need_source = npc_short_term_cache::need_source;

    SECTION( "inventory sweater: wear immediately, progressed" ) {
        item_location sweater = guy.i_add( item( itype_sweater ) );
        const auto sweater_uid = sweater->uid().get_value();
        const int wear_cost = guy.item_wear_cost( *sweater );
        REQUIRE( wear_cost > 0 );
        REQUIRE_FALSE( guy.is_wearing( itype_sweater ) );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        // One sweater may not resolve extreme cold, so progressed not satisfied.
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == 100 - wear_cost );
        const auto worn = guy.worn.worn_locations( guy );
        CHECK( std::count_if( worn.begin(), worn.end(), [&]( const item_location &loc ) {
            return loc->uid().get_value() == sweater_uid;
        } ) == 1 );
    }

    SECTION( "adjacent ground clothing: wear in place, progressed" ) {
        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        item sweater( itype_sweater );
        const int wear_cost = guy.item_wear_cost( sweater );
        REQUIRE( wear_cost > 0 );
        here.add_item_or_charges( adj, std::move( sweater ) );
        REQUIRE_FALSE( here.i_at( adj ).empty() );
        const auto sweater_uid = here.i_at( adj ).begin()->uid().get_value();
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.is_wearing( itype_sweater ) );
        CHECK( guy.get_moves() == 100 - wear_cost );
        const auto worn = guy.worn.worn_locations( guy );
        CHECK( std::count_if( worn.begin(), worn.end(), [&]( const item_location &loc ) {
            return loc->uid().get_value() == sweater_uid;
        } ) == 1 );
        CHECK( here.i_at( adj ).empty() );
    }

    SECTION( "unwearable item and absent item do not spend moves or transfer" ) {
        item_location rock = guy.i_add( item( itype_id( "rock" ) ) );
        const auto rock_uid = rock->uid().get_value();
        guy.set_moves( 100 );
        CHECK_FALSE( guy.wear_item_at( rock ) );
        CHECK_FALSE( guy.wear_item_at( item_location() ) );
        CHECK( guy.get_moves() == 100 );
        REQUIRE( rock );
        CHECK( rock->uid().get_value() == rock_uid );
    }

    SECTION( "distant ground clothing: move toward, progressed" ) {
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.add_item_or_charges( distant, item( itype_sweater ) );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.get_temperature_plan().active() );
        CHECK( guy.get_temperature_plan().source_kind == need_source::ground_clothing );
    }

    SECTION( "distant shelter: move toward at low danger, progressed" ) {
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );

        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.get_temperature_plan().active() );
        CHECK( guy.get_temperature_plan().source_kind == need_source::shelter );
    }

    SECTION( "shelter movement blocked by danger, deferred" ) {
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.ter_set( distant, ter_t_floor );
        here.build_map_cache( 0 );

        guy.set_ai_danger( NPC_DANGER_VERY_LOW + 1 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::deferred );
        CHECK( guy.get_temperature_plan().active() );
    }

    SECTION( "no warmth sources: impossible" ) {
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "NPC holds position at shelter until warmth recovers" ) {
        // Adjacent indoor tile; NPC can reach it in one step.
        const tripoint_bub_ms shelter = guy.pos_bub() + point::east;
        here.ter_set( shelter, ter_t_floor );
        here.build_map_cache( 0 );

        // First call: move into shelter.
        guy.set_moves( 100 );
        guy.execute_need_goal( "regulate_temperature" );
        REQUIRE( guy.pos_bub() == shelter );

        // NPC is indoors but still freezing. Shelter drops from
        // candidates (find_nearby_shelters returns empty indoors),
        // but the executor should hold position and return progressed,
        // not impossible, so follow/other goals don't pull the NPC out.
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        // holding (not progressed) so dispatch maps to npc_pause
        // which consumes moves, avoiding zero-move spin.
        CHECK( result == npc::need_result::holding );
        CHECK( guy.pos_bub() == shelter );
    }

    SECTION( "NPC at shelter switches to clothing when available" ) {
        // NPC starts indoors (on floor tile) but still cold.
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.build_map_cache( 0 );

        // No candidates: shelter empty (already indoors), no clothing.
        // Executor should hold position (holding, not progressed).
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        REQUIRE( result == npc::need_result::holding );

        // Now place distant clothing. The NPC should pursue it instead
        // of staying stuck indoors.
        const tripoint_bub_ms clothing = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( clothing, item( itype_sweater ) );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.get_temperature_plan().active() );
        CHECK( guy.get_temperature_plan().source_kind == need_source::ground_clothing );
    }

    SECTION( "clothing outranks shelter when clothing scores higher" ) {
        // Shelter at distance 2 (score -2), clothing at distance 4 (warmth ~30).
        // Clothing's warmth score beats shelter's negative-distance score.
        const tripoint_bub_ms shelter = guy.pos_bub() + tripoint( 2, 0, 0 );
        here.ter_set( shelter, ter_t_floor );
        const tripoint_bub_ms clothing = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.add_item_or_charges( clothing, item( itype_sweater ) );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        REQUIRE( result == npc::need_result::progressed );
        CHECK( guy.get_temperature_plan().target == here.get_abs( clothing ) );
        CHECK( guy.get_temperature_plan().source_kind == need_source::ground_clothing );
    }

    SECTION( "unreachable clothing times out then skips to second target" ) {
        // First sweater behind glass (visible, unreachable without bashing).
        const tripoint_bub_ms close = guy.pos_bub() + tripoint( 2, 0, 0 );
        for( const point &d : {
                 point::north, point::south, point::east, point::west,
                 point::north_west, point::north_east, point::south_west, point::south_east
             } ) {
            here.ter_set( close + d, ter_t_wall_glass );
        }
        here.add_item_or_charges( close, item( itype_sweater ) );
        // Second sweater in the open.
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 0, -4, 0 );
        here.add_item_or_charges( distant, item( itype_sweater ) );
        here.build_map_cache( 0 );

        auto cands = guy.find_temperature_candidates();
        REQUIRE( cands.size() >= 2 );

        // 5-turn no-progress timeout on first target.
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            guy.execute_need_goal( "regulate_temperature" );
        }
        REQUIRE( guy.get_temperature_plan().last_result == npc::need_result::impossible );

        // Next call skips the failed target and picks the second one.
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( guy.get_temperature_plan().active() );
        CHECK( guy.get_temperature_plan().target == here.get_abs( distant ) );
        CHECK( result == npc::need_result::progressed );
    }

    SECTION( "indoor hold returns holding, not blocked" ) {
        // NPC starts indoors, no warmth sources.
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::holding );
        // holding must not increment the no-progress counter
        CHECK( guy.plan_for( npc::need_goal_id::regulate_temperature ).no_progress_turns == 0 );
    }
}

TEST_CASE( "npc_regulate_temperature_commitment_lifecycle", "[npc][needs][temperature]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.rules.set_flag( ally_rule::allow_pick_up );

    map &here = get_map();

    SECTION( "commitment clears when warmth resolves" ) {
        // Place distant clothing so regulate_temperature activates.
        const tripoint_bub_ms distant = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( distant, item( itype_sweater ) );
        here.build_map_cache( 0 );

        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.set_moves( 100 );
        guy.move();
        REQUIRE( guy.get_committed_goal() == "regulate_temperature" );

        // Warm up the NPC so the predicate clears.
        guy.set_all_parts_temp_conv( BODYTEMP_NORM );
        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() != "regulate_temperature" );
    }

    SECTION( "stale impossible from prior cycle does not kill live commitment" ) {
        // No warmth sources: executor returns impossible.
        here.build_map_cache( 0 );
        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.set_moves( 100 );
        guy.move();
        // Commitment should have cleared (impossible).
        REQUIRE( guy.get_committed_goal() != "regulate_temperature" );

        // Now add a sweater to inventory and recommit.
        guy.i_add( item( itype_sweater ) );
        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.set_moves( 100 );
        guy.move();
        // The executor should have worn the sweater (progressed),
        // and the commitment should still be alive because warmth
        // is not yet resolved (still VERY_COLD).
        CHECK( guy.is_wearing( itype_sweater ) );
        behavior::character_oracle_t oracle( &guy );
        if( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running ) {
            CHECK( guy.get_committed_goal() == "regulate_temperature" );
        }
    }

    SECTION( "indoor hold does not produce zero-move spin" ) {
        // NPC starts indoors, no warmth sources.
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.build_map_cache( 0 );

        guy.set_committed_goal_for_test( "regulate_temperature" );
        const int moves_before = 100;
        guy.set_moves( moves_before );
        guy.move();
        // The NPC should have consumed moves (not spun at 0).
        CHECK( guy.get_moves() < moves_before );
    }

    SECTION( "cold NPC starting indoors without commitment stays put" ) {
        // Fresh BT evaluation, no prior regulate_temperature commitment.
        // NPC is cold, indoors, no warmth sources. The BT should
        // commit regulate_temperature (predicate sees indoors-hold case),
        // and the NPC should not leave shelter.
        here.ter_set( guy.pos_bub(), ter_t_floor );
        here.build_map_cache( 0 );
        REQUIRE( guy.get_committed_goal().empty() );

        const tripoint_bub_ms start = guy.pos_bub();
        guy.set_moves( 100 );
        guy.move();
        // NPC should stay indoors, not follow player outside.
        CHECK( guy.pos_bub() == start );
    }
}

// Same-category preemption: a more urgent executor need can interrupt a
// less urgent one when the committed goal is in holding or blocked state.
TEST_CASE( "same_category_preemption", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    // Player adjacent to NPC so following urgency stays near zero.
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 51, 0 } );
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();

    SECTION( "holding warmth preempted by critical thirst" ) {
        // Cold NPC indoors (holding), critically thirsty, water in inventory.
        // At current thresholds: warmth ~0.67, thirst ~0.88.
        // Thirst exceeds warmth + preempt_margin (0.15).
        get_weather().forced_temperature = units::from_celsius( -30 );
        here.ter_set( guy.pos_bub(), ter_t_floor );
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.set_thirst( 1050 );
        // Inventory water (in bottle) so has_water returns true and
        // BT selects drink_water.
        const item_group::ItemList water_items = item_group::items_from(
                    Item_spawn_data_test_bottle_water );
        guy.i_add( water_items.front() );
        here.build_map_cache( 0 );

        // Pre-commit regulate_temperature in holding state.
        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.plan_for( npc::need_goal_id::regulate_temperature ).last_result =
            npc::need_result::holding;

        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "drink_water" );
    }

    SECTION( "progressed warmth not preempted by moderate thirst" ) {
        // Cold NPC actively moving toward clothing (progressed).
        // Moderate thirst (600/1200 = 0.5) should NOT preempt because
        // the committed goal is making progress.
        get_weather().forced_temperature = units::from_celsius( -30 );
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.set_thirst( 600 );
        // Place clothing so regulate_temperature has a plan.
        const tripoint_bub_ms clothing = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.add_item_or_charges( clothing, item( itype_sweater ) );
        // Place water so drink_water is viable.
        const tripoint_bub_ms water = guy.pos_bub() + tripoint( 0, 3, 0 );
        here.ter_set( water, ter_t_water_sh );
        here.build_map_cache( 0 );

        // Pre-commit regulate_temperature in progressed state with an active plan.
        guy.set_committed_goal_for_test( "regulate_temperature" );
        npc::need_plan &wp = guy.plan_for( npc::need_goal_id::regulate_temperature );
        wp.goal = "regulate_temperature";
        wp.source_kind = npc::need_source::ground_clothing;
        wp.target = here.get_abs( clothing );
        wp.last_result = npc::need_result::progressed;

        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "regulate_temperature" );
    }

    SECTION( "progressed warmth preempted by critical thirst" ) {
        // Cold NPC actively moving toward clothing (progressed), but
        // critically thirsty (urgency > 0.75 critical threshold and
        // exceeds warmth urgency). Should preempt.
        get_weather().forced_temperature = units::from_celsius( -30 );
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.set_thirst( 1050 );
        const tripoint_bub_ms clothing = guy.pos_bub() + tripoint( 5, 0, 0 );
        here.add_item_or_charges( clothing, item( itype_sweater ) );
        const item_group::ItemList water_items = item_group::items_from(
                    Item_spawn_data_test_bottle_water );
        guy.i_add( water_items.front() );
        here.build_map_cache( 0 );

        guy.set_committed_goal_for_test( "regulate_temperature" );
        npc::need_plan &wp = guy.plan_for( npc::need_goal_id::regulate_temperature );
        wp.goal = "regulate_temperature";
        wp.source_kind = npc::need_source::ground_clothing;
        wp.target = here.get_abs( clothing );
        wp.last_result = npc::need_result::progressed;

        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "drink_water" );
    }

    SECTION( "deferred warmth preempted by urgent thirst" ) {
        // Cold NPC deferred (danger blocked movement). Urgent thirst
        // should preempt with the same margin as blocked state.
        get_weather().forced_temperature = units::from_celsius( -30 );
        guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
        guy.set_thirst( 1050 );
        const item_group::ItemList water_items = item_group::items_from(
                    Item_spawn_data_test_bottle_water );
        guy.i_add( water_items.front() );
        here.build_map_cache( 0 );

        guy.set_committed_goal_for_test( "regulate_temperature" );
        guy.plan_for( npc::need_goal_id::regulate_temperature ).last_result =
            npc::need_result::deferred;

        guy.set_moves( 100 );
        guy.move();
        CHECK( guy.get_committed_goal() == "drink_water" );
    }
}

TEST_CASE( "npc_fire_executor_contract", "[npc][needs][temperature][fire]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();
    here.build_map_cache( 0 );

    SECTION( "empty lighter + firewood: no fire plan" ) {
        // Raw lighter has no butane charges.
        guy.i_add( item( itype_lighter ) );
        guy.i_add( item( itype_2x4 ) );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        // No usable firestarter, no clothing, and grass is not shelter.
        // Should fall through to impossible (no warmth candidates).
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "charged lighter + no firewood + nonflammable tiles: impossible" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        // No firewood. Set all adjacent tiles to non-flammable concrete.
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::impossible );
    }

    SECTION( "charged lighter + adjacent flammable fuel: progressed" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.furn_set( adj, furn_f_firering );
        here.add_item_or_charges( adj, item( itype_2x4 ) );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( adj ) );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        // Lighter is fast enough for instant fire or activity.
        CHECK( ( here.get_field( adj, fd_fire ) || guy.activity ) );
    }

    SECTION( "charged lighter + firewood + fire ring: starts fire in the ring" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        // Default terrain is t_grass (outdoor, non-flammable, not shelter).
        // Verify preconditions: fire spot exists, no shelter/clothing candidates.
        const tripoint_bub_ms ring = guy.pos_bub() + point::east;
        here.furn_set( ring, furn_f_firering );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_fire_spot().has_value() );
        REQUIRE( guy.find_nearby_warm_clothing().empty() );
        REQUIRE( guy.find_nearby_shelters().empty() );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        REQUIRE( guy.get_temperature_plan().active() );
        REQUIRE( guy.get_temperature_plan().source_kind == npc_short_term_cache::need_source::fire_spot );
        const tripoint_bub_ms target = here.get_bub( guy.get_temperature_plan().target );
        CHECK( target == ring );
        CHECK( ( here.get_field( target, fd_fire ) || guy.activity ) );
    }

    SECTION( "adjacent fire already exists: holding" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        here.add_field( adj, fd_fire, 1, 10_minutes );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::holding );
    }

    SECTION( "creature on adjacent tile: fire spot skips it" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        // Block all adjacent tiles except east with walls.
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != guy.pos_bub() + point::east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        here.furn_set( east, furn_f_firering );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );
        // Place a monster on the only open tile.
        monster &mon = spawn_test_monster( "mon_zombie", east );
        ( void ) mon;
        here.build_map_cache( 0 );
        CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::occupied );

        // No valid fire spot (only open tile has a creature).
        CHECK_FALSE( guy.find_fire_spot().has_value() );
    }

    SECTION( "NPC_NO_GO zone on adjacent tile: fire spot skips it" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        // Block all adjacent tiles except east with walls.
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != guy.pos_bub() + point::east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        here.furn_set( east, furn_f_firering );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );
        // NPC_NO_GO zone covering the east tile.
        const tripoint_abs_ms east_abs = guy.pos_abs() + tripoint::east;
        zone_manager &mgr = zone_manager::get_manager();
        mgr.add( "test_no_go", zone_type_NPC_NO_GO, guy.get_fac_id(),
                 false, true, east_abs, east_abs );
        mgr.cache_data();
        CHECK( guy.check_fire_spot( here.get_bub( east_abs ) ).check == npc::fire_spot_check::no_go );
        here.build_map_cache( 0 );

        CHECK_FALSE( guy.find_fire_spot().has_value() );

        mgr.clear();
        mgr.cache_data();
    }

    SECTION( "wielded firewood not burned as fuel" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        // Wield a 2x4 (FIREWOOD flag, melee_bash 16).
        item plank( itype_2x4 );
        guy.wield( plank );
        REQUIRE( guy.get_wielded_item() );
        REQUIRE( guy.get_wielded_item()->typeId() == itype_2x4 );
        // Also add a 2x4 to inventory so there IS valid fuel.
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms ring = guy.pos_bub() + point::east;
        here.furn_set( ring, furn_f_firering );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_fire_spot().has_value() );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        // The wielded weapon must still be a 2x4.
        REQUIRE( guy.get_wielded_item() );
        CHECK( guy.get_wielded_item()->typeId() == itype_2x4 );
        int planks_in_ring = 0;
        for( const item &it : here.i_at( ring ) ) {
            planks_in_ring += it.typeId() == itype_2x4 ? 1 : 0;
        }
        CHECK( planks_in_ring == 1 );
    }

    SECTION( "only wielded firewood: no fuel, impossible" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        item plank( itype_2x4 );
        guy.wield( plank );
        REQUIRE( guy.get_wielded_item() );
        // No inventory firewood. All adjacent tiles are non-flammable.
        // find_fire_spot should return nullopt (no safe fuel available).
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() ) {
                here.ter_set( p, ter_t_concrete );
            }
        }
        here.furn_set( guy.pos_bub() + point::east, furn_f_firering );
        here.build_map_cache( 0 );
        CHECK_FALSE( guy.find_fire_spot().has_value() );
        CHECK( guy.check_fire_spot( guy.pos_bub() + point::east ).check ==
               npc::fire_spot_check::no_fuel );
    }

    SECTION( "indoors, next to a table and a chair" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        const tripoint_bub_ms north = guy.pos_bub() + point::north;
        const tripoint_bub_ms west = guy.pos_bub() + point::west;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            const bool open = p == guy.pos_bub() || p == east || p == north || p == west;
            here.ter_set( p, open ? ter_t_floor : ter_t_concrete_wall );
        }
        here.furn_set( east, furn_f_table );
        here.furn_set( north, furn_f_chair );
        const auto fires_near = [&]() {
            int n = 0;
            for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 2 ) ) {
                n += here.get_field( p, fd_fire ) != nullptr ? 1 : 0;
            }
            return n;
        };
        const auto planks_at = [&]( const tripoint_bub_ms & p ) {
            int n = 0;
            for( const item &it : here.i_at( p ) ) {
                n += it.typeId() == itype_2x4 ? 1 : 0;
            }
            return n;
        };
        // a lighter lights through the activity; run it to the end so its fire is on the map
        const auto regulate_temperature = [&]() {
            guy.set_moves( 100 );
            const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( guy.activity ) {
                REQUIRE( process_activity_bounded( guy, 100, 2000 ) );
            }
            return result;
        };

        SECTION( "table and chair are not hearths" ) {
            here.build_map_cache( 0 );
            REQUIRE( here.has_flag( ter_furn_flag::TFLAG_INDOORS, guy.pos_bub() ) );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::not_a_hearth );
            CHECK( guy.check_fire_spot( north ).check == npc::fire_spot_check::not_a_hearth );
            const npc::need_result result = regulate_temperature();
            CHECK( result == npc::need_result::holding );
            CHECK_FALSE( guy.find_fire_spot().has_value() );
            CHECK( fires_near() == 0 );
            CHECK( here.furn( east ) == furn_f_table );
            CHECK( here.furn( north ) == furn_f_chair );
            CHECK( guy.has_amount( itype_2x4, 1 ) );
        }

        SECTION( "brazier with fire fueled by NPC's own firewood" ) {
            here.furn_set( west, furn_f_brazier );
            here.build_map_cache( 0 );
            CHECK( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( west ) );
            CHECK( guy.check_fire_spot( west ).check == npc::fire_spot_check::own_fuel );
            const npc::need_result result = regulate_temperature();
            CHECK( result == npc::need_result::progressed );
            CHECK( here.get_field( west, fd_fire ) != nullptr );
            CHECK( fires_near() == 1 );
            CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
            CHECK( planks_at( west ) == 1 );
            CHECK( here.furn( east ) == furn_f_table );
            CHECK( here.furn( north ) == furn_f_chair );
            WHEN( "looks around and seeks warmth again" ) {
                const tripoint_bub_ms stand = guy.pos_bub();
                guy.regen_ai_cache();
                guy.set_moves( 100 );
                const npc::need_result again = guy.execute_need_goal( "regulate_temperature" );
                THEN( "it stays at the fire it lit" ) {
                    CHECK_FALSE( guy.has_effect( effect_npc_fire_bad ) );
                    CHECK( again == npc::need_result::holding );
                    CHECK( guy.pos_bub() == stand );
                }
            }
        }

        SECTION( "planned brazier that became a table lights nothing" ) {
            here.furn_set( west, furn_f_brazier );
            here.build_map_cache( 0 );
            npc::need_plan &plan = guy.plan_for( npc::need_goal_id::regulate_temperature );
            plan.goal = "regulate_temperature";
            plan.source_kind = npc_short_term_cache::need_source::fire_spot;
            plan.target = here.get_abs( west );
            here.furn_set( west, furn_f_table );
            here.build_map_cache( 0 );
            const npc::need_result result = regulate_temperature();
            CHECK( result == npc::need_result::holding );
            CHECK( fires_near() == 0 );
            CHECK( here.furn( west ) == furn_f_table );
            CHECK( guy.has_amount( itype_2x4, 1 ) );
            CHECK_FALSE( guy.get_temperature_plan().active() );
        }
    }

    SECTION( "items already in a fireplace" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_fireplace );
        const auto planks_in_hearth = [&]() {
            int n = 0;
            for( const item &it : here.i_at( east ) ) {
                n += it.typeId() == itype_2x4 ? 1 : 0;
            }
            return n;
        };

        GIVEN( "a plank another faction owns" ) {
            item plank( itype_2x4 );
            plank.set_owner( faction_debuggers );
            item &placed = here.add_item_or_charges( east, plank );
            here.build_map_cache( 0 );
            REQUIRE_FALSE( guy.may_take( item_location( map_cursor( east ), &placed ) ) );

            WHEN( "the NPC has no firewood of its own" ) {
                CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::items_not_fuel );
                guy.set_moves( 100 );
                const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
                THEN( "plank is not fuel, nothing is lit" ) {
                    CHECK_FALSE( guy.find_fire_spot().has_value() );
                    CHECK( result == npc::need_result::impossible );
                    CHECK( guy.activity.id() != ACT_START_FIRE );
                    CHECK( here.get_field( east, fd_fire ) == nullptr );
                    CHECK( planks_in_hearth() == 1 );
                }
            }
            WHEN( "the NPC has its own plank" ) {
                guy.i_add( item( itype_2x4 ) );
                CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::items_not_fuel );
                guy.set_moves( 100 );
                const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
                THEN( "fireplace is passed over, its own plank stays packed" ) {
                    CHECK_FALSE( guy.find_fire_spot().has_value() );
                    CHECK( result == npc::need_result::impossible );
                    CHECK( guy.activity.id() != ACT_START_FIRE );
                    CHECK( guy.has_amount( itype_2x4, 1 ) );
                    CHECK( planks_in_hearth() == 1 );
                }
            }
        }

        GIVEN( "unowned plank, and a plank in the pack" ) {
            here.add_item_or_charges( east, item( itype_2x4 ) );
            guy.i_add( item( itype_2x4 ) );
            here.build_map_cache( 0 );
            WHEN( "it seeks warmth" ) {
                REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );
                CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::tile_fuel );
                guy.set_moves( 100 );
                const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
                THEN( "it lights the plank in the fireplace and keeps its own" ) {
                    CHECK( result == npc::need_result::progressed );
                    CHECK( ( guy.activity.id() == ACT_START_FIRE ||
                             here.get_field( east, fd_fire ) != nullptr ) );
                    CHECK( guy.has_amount( itype_2x4, 1 ) );
                    CHECK( planks_in_hearth() == 1 );
                }
            }
        }
    }

    SECTION( "a cudgel left in a fire ring is not burned" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_firering );
        // a weapon, not clothing: execute_regulate_temperature dresses from adjacent clothing first
        const item &cudgel = here.add_item_or_charges( east, item( itype_cudgel ) );
        REQUIRE( cudgel.flammable() );
        REQUIRE_FALSE( cudgel.has_flag( json_flag_FIREWOOD ) );
        REQUIRE_FALSE( cudgel.has_flag( json_flag_TINDER ) );
        here.build_map_cache( 0 );
        REQUIRE( guy.find_nearby_warm_clothing().empty() );
        CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::items_not_fuel );

        guy.set_moves( 100 );
        const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK_FALSE( guy.find_fire_spot().has_value() );
        CHECK( result == npc::need_result::impossible );
        CHECK( guy.activity.id() != ACT_START_FIRE );
        CHECK( guy.has_amount( itype_2x4, 1 ) );
        CHECK( here.i_at( east ).size() == 1 );
    }

    SECTION( "hearth checked again when fire takes" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_firering );
        here.build_map_cache( 0 );
        const auto light_until_done = [&]() {
            for( int turn = 0; turn < 1000 && guy.activity; ++turn ) {
                guy.set_moves( 100 );
                guy.activity.do_turn( guy );
            }
        };
        GIVEN( "NPC starts lighting its own plank" ) {
            guy.set_moves( 100 );
            REQUIRE( guy.execute_need_goal( "regulate_temperature" ) == npc::need_result::progressed );
            REQUIRE( guy.activity.id() == ACT_START_FIRE );
            WHEN( "cudgel dropped into the ring before the fire takes" ) {
                here.add_item_or_charges( east, item( itype_cudgel ) );
                Messages::clear_messages();
                light_until_done();
                // entering a section clears message log
                const std::string expected = string_format( "%s can't light a fire there.",
                                             guy.get_name() );
                const std::vector<std::pair<std::string, std::string>> msgs =
                            Messages::recent_messages( 0 );
                const bool told = std::any_of( msgs.begin(), msgs.end(),
                [&]( const std::pair<std::string, std::string> &m ) {
                    return m.second == expected;
                } );
                THEN( "no fire lit, cudgel stays, player told" ) {
                    CHECK_FALSE( guy.activity );
                    CHECK( here.get_field( east, fd_fire ) == nullptr );
                    CHECK( here.i_at( east ).size() == 2 );
                    CHECK( told );
                }
            }
            WHEN( "nothing changes before the fire takes" ) {
                light_until_done();
                THEN( "fire is lit" ) {
                    CHECK_FALSE( guy.activity );
                    CHECK( here.get_field( east, fd_fire ) != nullptr );
                }
            }
        }
    }

    SECTION( "ash from old fire doesn't block the ring" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_firering );
        const item &ash = here.add_item_or_charges( east, item( itype_ash ) );
        REQUIRE_FALSE( ash.flammable() );
        here.build_map_cache( 0 );

        CHECK( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );
        CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::own_fuel );
        guy.set_moves( 100 );
        const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );
        CHECK( ( guy.activity.id() == ACT_START_FIRE || here.get_field( east, fd_fire ) != nullptr ) );
        CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
    }

    SECTION( "which fire containers are hearths" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        const auto regulate_temperature = [&]() {
            guy.set_moves( 100 );
            const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( guy.activity ) {
                REQUIRE( process_activity_bounded( guy, 100, 2000 ) );
            }
            return result;
        };
        const auto passed_over = [&]( const npc::need_result result ) {
            CHECK_FALSE( guy.find_fire_spot().has_value() );
            CHECK( result == npc::need_result::impossible );
            CHECK( here.get_field( east, fd_fire ) == nullptr );
            CHECK( guy.has_amount( itype_2x4, 1 ) );
        };

        GIVEN( "clay oven the NPC can't walk into" ) {
            here.furn_set( east, furn_f_clay_oven );
            here.build_map_cache( 0 );
            REQUIRE( here.move_cost( east ) == 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::own_fuel );
            WHEN( "it seeks warmth" ) {
                const npc::need_result result = regulate_temperature();
                THEN( "fire burns in the oven, fed with its own plank" ) {
                    CHECK( result == npc::need_result::progressed );
                    CHECK( here.get_field( east, fd_fire ) != nullptr );
                    CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
                    CHECK( here.furn( east ) == furn_f_clay_oven );
                }
                AND_WHEN( "looks around and seeks warmth again" ) {
                    guy.regen_ai_cache();
                    guy.set_moves( 100 );
                    const npc::need_result again = guy.execute_need_goal( "regulate_temperature" );
                    THEN( "it stays at the oven" ) {
                        CHECK_FALSE( guy.has_effect( effect_npc_fire_bad ) );
                        CHECK( again == npc::need_result::holding );
                    }
                }
            }
        }
        GIVEN( "empty charcoal kiln" ) {
            here.furn_set( east, furn_f_kiln_empty );
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::not_a_hearth );
            const npc::need_result result = regulate_temperature();
            THEN( "it is no hearth and stays an empty kiln" ) {
                passed_over( result );
                CHECK( here.furn( east ) == furn_f_kiln_empty );
            }
        }
        GIVEN( "gas oven" ) {
            here.furn_set( east, furn_f_gas_oven );
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::not_a_hearth );
            const npc::need_result result = regulate_temperature();
            THEN( "it is no hearth" ) {
                passed_over( result );
            }
        }
        GIVEN( "fire ring inside a firewood source zone" ) {
            here.furn_set( east, furn_f_firering );
            zone_manager &mgr = zone_manager::get_manager();
            on_out_of_scope clear_zones( [&mgr]() {
                mgr.clear();
                mgr.cache_data();
            } );
            const tripoint_abs_ms east_abs = here.get_abs( east );
            mgr.add( "test_firewood", zone_type_SOURCE_FIREWOOD, faction_your_followers,
                     false, true, east_abs, east_abs );
            mgr.cache_data();
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::firewood_source );
            const npc::need_result result = regulate_temperature();
            THEN( "the pile is not burned" ) {
                passed_over( result );
            }
        }
        GIVEN( "fire ring holding a firewood source trap" ) {
            here.furn_set( east, furn_f_firering );
            here.trap_set( east, tr_firewood_source );
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::firewood_source );
            const npc::need_result result = regulate_temperature();
            THEN( "the pile is not burned" ) {
                passed_over( result );
            }
        }
    }

    SECTION( "what a hearth may hold" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        const auto regulate_temperature = [&]() {
            guy.set_moves( 100 );
            const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( guy.activity ) {
                REQUIRE( process_activity_bounded( guy, 100, 2000 ) );
            }
            return result;
        };
        const auto planks_near = [&]() {
            int n = 0;
            for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 2 ) ) {
                for( const item &it : here.i_at( p ) ) {
                    n += it.typeId() == itype_2x4 ? 1 : 0;
                }
            }
            return n;
        };
        // worked out apart from the NPC's check: a contained fire acts on an item
        // that is not UNBREAKABLE when simulate_burn is positive
        const auto burns_contained = []( const item & it ) {
            fire_data probe( 1, true );
            return !it.has_flag( json_flag_UNBREAKABLE ) && it.simulate_burn( probe ) > 0.0f;
        };

        GIVEN( "empty glass bottle in a fire ring" ) {
            here.furn_set( east, furn_f_firering );
            const item &bottle = here.add_item_or_charges( east, item( itype_bottle_glass ) );
            // it gives no fuel, yet a contained fire shatters it
            REQUIRE_FALSE( bottle.flammable() );
            REQUIRE( burns_contained( bottle ) );
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::items_not_fuel );
            const npc::need_result result = regulate_temperature();
            THEN( "ring is passed over, bottle stays whole" ) {
                CHECK_FALSE( guy.find_fire_spot().has_value() );
                CHECK( result == npc::need_result::impossible );
                CHECK( here.get_field( east, fd_fire ) == nullptr );
                CHECK( guy.has_amount( itype_2x4, 1 ) );
            }
        }
        GIVEN( "leaves in a fire ring, which carry the fuel flags but give no fuel" ) {
            here.furn_set( east, furn_f_firering );
            const item &leaves = here.add_item_or_charges( east, item( itype_leaves ) );
            REQUIRE( leaves.has_flag( json_flag_FIREWOOD ) );
            REQUIRE( leaves.has_flag( json_flag_TINDER ) );
            REQUIRE_FALSE( leaves.flammable() );
            here.build_map_cache( 0 );
            REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::own_fuel );
            const npc::need_result result = regulate_temperature();
            THEN( "its own plank goes in and the fire is lit" ) {
                CHECK( result == npc::need_result::progressed );
                CHECK( here.get_field( east, fd_fire ) != nullptr );
                CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
            }
        }
        GIVEN( "an empty makeshift brazier" ) {
            here.furn_set( east, furn_f_makeshift_brazier );
            here.build_map_cache( 0 );
            REQUIRE( here.free_volume( east ) >= item( itype_2x4 ).volume() );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::own_fuel );
            const npc::need_result result = regulate_temperature();
            THEN( "plank goes in, fire is lit" ) {
                CHECK( result == npc::need_result::progressed );
                CHECK( here.get_field( east, fd_fire ) != nullptr );
                CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
            }
        }
        GIVEN( "makeshift brazier with rocks, too full for the plank" ) {
            here.furn_set( east, furn_f_makeshift_brazier );
            for( int i = 0; i < 4; ++i ) {
                here.add_item_or_charges( east, item( itype_rock ) );
            }
            for( const item &it : here.i_at( east ) ) {
                REQUIRE_FALSE( burns_contained( it ) );
            }
            REQUIRE( here.free_volume( east ) < item( itype_2x4 ).volume() );
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::no_room );
            const npc::need_result result = regulate_temperature();
            THEN( "brazier passed over, plank stays packed" ) {
                CHECK_FALSE( guy.find_fire_spot().has_value() );
                CHECK( result == npc::need_result::impossible );
                CHECK( here.get_field( east, fd_fire ) == nullptr );
                CHECK( guy.has_amount( itype_2x4, 1 ) );
                CHECK( planks_near() == 0 );
            }
        }
    }

    SECTION( "carried firewood that gives no fuel" ) {
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_firering );
        const item_location leaves = guy.i_add( item( itype_leaves ) );
        REQUIRE( leaves );
        REQUIRE( leaves->has_flag( json_flag_FIREWOOD ) );
        REQUIRE( leaves->has_flag( json_flag_TINDER ) );
        REQUIRE_FALSE( leaves->flammable() );
        const auto regulate_temperature = [&]() {
            guy.set_moves( 100 );
            const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( guy.activity ) {
                REQUIRE( process_activity_bounded( guy, 100, 2000 ) );
            }
            return result;
        };
        const auto fires_near = [&]() {
            int n = 0;
            for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 2 ) ) {
                n += here.get_field( p, fd_fire ) != nullptr ? 1 : 0;
            }
            return n;
        };

        GIVEN( "only leaves in pack" ) {
            here.build_map_cache( 0 );
            CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::no_fuel );
            WHEN( "it seeks warmth" ) {
                const npc::need_result result = regulate_temperature();
                THEN( "ring is passed over, leaves stay packed" ) {
                    CHECK_FALSE( guy.find_fire_spot().has_value() );
                    CHECK( result == npc::need_result::impossible );
                    CHECK( fires_near() == 0 );
                    CHECK( guy.has_amount( itype_leaves, 1 ) );
                    CHECK( here.i_at( east ).empty() );
                }
            }
        }
        GIVEN( "leaves then a plank in the pack" ) {
            guy.i_add( item( itype_2x4 ) );
            here.build_map_cache( 0 );
            const npc::fire_spot_verdict spot = guy.check_fire_spot( east );
            CHECK( spot.check == npc::fire_spot_check::own_fuel );
            REQUIRE( spot.firewood );
            CHECK( spot.firewood->typeId() == itype_2x4 );
            WHEN( "it seeks warmth" ) {
                const npc::need_result result = regulate_temperature();
                THEN( "plank goes in, fire is lit" ) {
                    CHECK( result == npc::need_result::progressed );
                    CHECK( here.get_field( east, fd_fire ) != nullptr );
                    CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
                    CHECK( guy.has_amount( itype_leaves, 1 ) );
                }
            }
        }
    }

    SECTION( "carried tinder is not carried fuel" ) {
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() && p != east ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.furn_set( east, furn_f_firering );
        const item_location paper = guy.i_add( item( itype_paper, calendar::turn, 1 ) );
        REQUIRE( paper );
        REQUIRE( paper->has_flag( json_flag_TINDER ) );
        REQUIRE_FALSE( paper->has_flag( json_flag_FIREWOOD ) );
        REQUIRE( paper->flammable() );
        const auto regulate_temperature = [&]() {
            guy.set_moves( 100 );
            const npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( guy.activity ) {
                REQUIRE( process_activity_bounded( guy, 1000, 20000 ) );
            }
            return result;
        };
        const auto fires_near = [&]() {
            int n = 0;
            for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 2 ) ) {
                n += here.get_field( p, fd_fire ) != nullptr ? 1 : 0;
            }
            return n;
        };
        const auto paper_and_plank = [&]( const bool tool_takes_tinder ) {
            WHEN( "only paper is packed" ) {
                here.build_map_cache( 0 );
                CHECK( guy.check_fire_spot( east ).check == npc::fire_spot_check::no_fuel );
                const npc::need_result result = regulate_temperature();
                THEN( "ring is passed over, paper stays packed" ) {
                    CHECK_FALSE( guy.find_fire_spot().has_value() );
                    CHECK( result == npc::need_result::impossible );
                    CHECK( fires_near() == 0 );
                    CHECK( guy.has_charges( itype_paper, 1 ) );
                    CHECK( here.i_at( east ).empty() );
                }
            }
            WHEN( "a plank is packed after the paper" ) {
                guy.i_add( item( itype_2x4 ) );
                here.build_map_cache( 0 );
                const npc::fire_spot_verdict spot = guy.check_fire_spot( east );
                CHECK( spot.check == npc::fire_spot_check::own_fuel );
                REQUIRE( spot.firewood );
                CHECK( spot.firewood->typeId() == itype_2x4 );
                const npc::need_result result = regulate_temperature();
                THEN( "plank goes in, fire is lit" ) {
                    CHECK( result == npc::need_result::progressed );
                    CHECK( here.get_field( east, fd_fire ) != nullptr );
                    CHECK_FALSE( guy.has_amount( itype_2x4, 1 ) );
                    // tool burns the paper as tinder or leaves it packed
                    CHECK( guy.has_charges( itype_paper, 1 ) != tool_takes_tinder );
                }
            }
        };

        GIVEN( "a lighter" ) {
            guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
            paper_and_plank( false );
        }
        GIVEN( "flint and steel, which needs tinder" ) {
            const item_location flint = guy.i_add( item( itype_flint_steel ) );
            REQUIRE( flint );
            REQUIRE( flint->has_flag( json_flag_REQUIRES_TINDER ) );
            paper_and_plank( true );
        }
    }
}

// Thirsty NPCs with only forageable fruit nearby should treat harvestable
// terrain as a water source (fruits have positive quench).
TEST_CASE( "npc_harvest_for_water", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    // Apple tree requires autumn to be harvestable. set_time refreshes
    // light/visibility caches needed for NPC sees() checks.
    set_time( calendar::turn_zero + 2 * calendar::season_length() + 12_hours );

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 200 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();
    const tripoint_bub_ms tree_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
    here.ter_set( tree_pos, ter_t_tree_apple );
    here.build_map_cache( 0 );
    REQUIRE( here.is_harvestable( tree_pos ) );

    // Precondition: the harvestable function finds the tree.
    REQUIRE_FALSE( guy.find_nearby_harvestable( false ).empty() );

    // No ground drinks, no water terrain, no camp water. Only the
    // harvestable apple tree. Water candidates must include it.
    auto candidates = guy.find_water_candidates();
    CHECK_FALSE( candidates.empty() );
}

// start_fire is a stale-save compat goal. The commitment block still
// clears it when the BT selects a different goal.
TEST_CASE( "start_fire_does_not_block_needs_forever", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 51, 0 } );
    set_time_to_day();
    get_weather().forced_temperature = 20_C;

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 900 );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    // Give water so the BT can select drink_water.
    const item_group::ItemList water_items = item_group::items_from(
                Item_spawn_data_test_bottle_water );
    guy.i_add( water_items.front() );

    map &here = get_map();
    here.build_map_cache( 0 );

    // Pre-commit start_fire.  The NPC is warm (no warmth need), so the
    // BT will return drink_water instead of start_fire.  The BT-fallthrough
    // completion check should clear the start_fire commitment.
    guy.set_committed_goal_for_test( "start_fire" );
    guy.set_moves( 100 );
    guy.move();
    CHECK( guy.get_committed_goal() != "start_fire" );
}

// External commitment clears (dialogue, schedule transitions) must also
// clear executor plan and failed-target state.
TEST_CASE( "clear_committed_goal_clears_executor_state", "[npc][needs]" )
{
    clear_map_without_vision();
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );

    // Simulate an active eat_food plan with failed targets.
    guy.set_committed_goal_for_test( "eat_food" );
    npc::need_plan &fp = guy.plan_for( npc::need_goal_id::eat_food );
    fp.goal = "eat_food";
    fp.source_kind = npc::need_source::ground_item;
    fp.target = tripoint_abs_ms{ 55, 50, 0 };
    fp.last_result = npc::need_result::progressed;
    fp.no_progress_turns = 3;
    guy.failed_targets_for( npc::need_goal_id::eat_food ).insert(
        tripoint_abs_ms{ 60, 50, 0 } );

    // clear_committed_goal must reset everything.
    guy.clear_committed_goal();
    CHECK( guy.get_committed_goal().empty() );
    CHECK_FALSE( fp.active() );
    CHECK( fp.no_progress_turns == 0 );
    CHECK( guy.failed_targets_for( npc::need_goal_id::eat_food ).empty() );
}

// Camp candidates must never become sticky plan targets.  The step-3
// acquisition loop skips camp_food/camp_water source kinds.  After any
// executor run, the plan's source_kind must never be a camp type.
TEST_CASE( "camp_candidates_not_planned", "[npc][needs][camp]" )
{
    clear_avatar();
    clear_map_without_vision();
    get_player_character().camps.clear();
    map &m = get_map();

    const tripoint_bub_ms mid{ MAPSIZE_X / 2, MAPSIZE_Y / 2, 0 };
    const tripoint_abs_ms zone_loc = m.get_abs( mid );
    REQUIRE( m.inbounds( zone_loc ) );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_FOOD, your_fac, {}, "food" );
    mapgen_place_zone( zone_loc, zone_loc, zone_type_CAMP_STORAGE, your_fac, {}, "storage" );
    faction *camp_faction = get_player_character().get_faction();
    const tripoint_abs_omt this_omt = project_to<coords::omt>( zone_loc );
    m.add_camp( this_omt, "faction_camp" );
    std::optional<basecamp *> bcp = overmap_buffer.find_camp( this_omt.xy() );
    REQUIRE( !!bcp );
    basecamp *test_camp = *bcp;
    test_camp->define_camp( this_omt, "faction_base_bare_bones_NPC_camp_0", false );
    test_camp->set_owner( your_fac );

    // Stock the camp larder.
    camp_faction->empty_food_supply();
    camp_faction->debug_food_supply().emplace_back( calendar::turn_zero, nutrients{} );
    camp_faction->debug_food_supply().back().second.calories = 500 * 1000;
    REQUIRE( camp_faction->food_supply().kcal() >= 500 );

    npc &guy = spawn_npc( mid.xy(), "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );
    m.build_map_cache( 0 );

    // Camp food is in the candidate list.
    auto cands = guy.find_food_candidates();
    bool has_camp = false;
    for( const npc_short_term_cache::need_candidate &c : cands ) {
        if( c.source_kind == npc::need_source::camp_food ) {
            has_camp = true;
        }
    }
    REQUIRE( has_camp );

    // Run the executor. Regardless of whether step-1 camp consumption
    // succeeds or the executor falls through to step-3, the plan must
    // never target a camp source.
    guy.set_committed_goal_for_test( "eat_food" );
    guy.set_moves( 100 );
    guy.execute_need_goal( "eat_food" );
    const npc::need_plan &fp = guy.plan_for( npc::need_goal_id::eat_food );
    CHECK( fp.source_kind != npc::need_source::camp_food );
    CHECK( fp.source_kind != npc::need_source::camp_water );
}

TEST_CASE( "need_goal_id_helpers", "[npc][needs]" )
{
    // goal_id_for maps known executor goal strings to typed IDs.
    REQUIRE( npc::goal_id_for( "eat_food" ).has_value() );
    CHECK( *npc::goal_id_for( "eat_food" ) == npc::need_goal_id::eat_food );
    REQUIRE( npc::goal_id_for( "drink_water" ).has_value() );
    CHECK( *npc::goal_id_for( "drink_water" ) == npc::need_goal_id::drink_water );
    REQUIRE( npc::goal_id_for( "regulate_temperature" ).has_value() );
    CHECK( *npc::goal_id_for( "regulate_temperature" ) == npc::need_goal_id::regulate_temperature );

    REQUIRE( npc::goal_id_for( "go_to_sleep" ).has_value() );
    CHECK( *npc::goal_id_for( "go_to_sleep" ) == npc::need_goal_id::go_to_sleep );

    // Non-executor goals return nullopt.
    CHECK_FALSE( npc::goal_id_for( "follow_player" ).has_value() );
    CHECK_FALSE( npc::goal_id_for( "idle" ).has_value() );
    CHECK_FALSE( npc::goal_id_for( "" ).has_value() );

    // is_executor_goal convenience wrapper.
    CHECK( npc::is_executor_goal( "eat_food" ) );
    CHECK( npc::is_executor_goal( "drink_water" ) );
    CHECK( npc::is_executor_goal( "regulate_temperature" ) );
    CHECK( npc::is_executor_goal( "go_to_sleep" ) );
    CHECK_FALSE( npc::is_executor_goal( "follow_player" ) );
    CHECK_FALSE( npc::is_executor_goal( "idle" ) );
}

TEST_CASE( "need_goal_id_plan_accessors", "[npc][needs]" )
{
    clear_map_without_vision();
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );

    // plan_for returns the correct underlying cache member.
    // Capture non-const result first to avoid unsequenced calls in CHECK.
    npc::need_plan *food_ptr = &guy.plan_for( npc::need_goal_id::eat_food );
    npc::need_plan *water_ptr = &guy.plan_for( npc::need_goal_id::drink_water );
    npc::need_plan *warmth_ptr = &guy.plan_for( npc::need_goal_id::regulate_temperature );
    npc::need_plan *sleep_ptr = &guy.plan_for( npc::need_goal_id::go_to_sleep );
    CHECK( food_ptr == &guy.get_food_plan() );
    CHECK( water_ptr == &guy.get_water_plan() );
    CHECK( warmth_ptr == &guy.get_temperature_plan() );
    CHECK( sleep_ptr == &guy.get_sleep_plan() );

    // clear_need_state resets both plan and failed targets.
    npc::need_plan &fp = guy.plan_for( npc::need_goal_id::eat_food );
    fp.goal = "eat_food";
    fp.no_progress_turns = 3;
    guy.failed_targets_for( npc::need_goal_id::eat_food ).insert(
        tripoint_abs_ms{ 1, 2, 0 } );
    guy.clear_need_state( npc::need_goal_id::eat_food );
    CHECK_FALSE( fp.active() );
    CHECK( fp.no_progress_turns == 0 );
    CHECK( guy.failed_targets_for( npc::need_goal_id::eat_food ).empty() );
}

// Failed-target history survives impossible dispatch so the same bad
// target is not immediately reacquired. Targets clear naturally when
// all candidates are exhausted (one tick to flush) or on satisfaction.
TEST_CASE( "impossible_dispatch_preserves_failed_targets", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_stored_kcal( 20000 );
    guy.set_hunger( -1 );
    guy.set_thirst( 0 );
    // no obligation: trip is judged on its destination alone
    REQUIRE_FALSE( guy.obligation_reach() );

    map &here = get_map();

    // Place food behind glass walls -- visible but unreachable without
    // bashing.  The executor will target it and time out after 5 turns,
    // populating food_failed_targets.
    const tripoint_bub_ms food_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
    for( const point &d : {
             point::north, point::south, point::east, point::west,
             point::north_west, point::north_east, point::south_west, point::south_east
         } ) {
        here.ter_set( food_pos + d, ter_t_wall_glass );
    }
    here.add_item_or_charges( food_pos, item( itype_sandwich_cheese_grilled ) );
    here.build_map_cache( 0 );

    // Step 1: Run the executor for 5 turns to hit the no-progress timeout.
    guy.set_committed_goal_for_test( "eat_food" );
    npc::need_result result = npc::need_result::idle;
    for( int turn = 0; turn < 5; ++turn ) {
        guy.set_moves( 100 );
        result = guy.execute_need_goal( "eat_food" );
    }
    REQUIRE( result == npc::need_result::impossible );
    // The timeout path inserts the target into failed_targets.
    REQUIRE_FALSE( guy.failed_targets_for( npc::need_goal_id::eat_food ).empty() );

    // Simulate the dispatch impossible path (normally done by move()).
    // Dispatch clears the plan but preserves failed-target history so the
    // same bad target is not immediately reacquired.
    if( auto gid = npc::goal_id_for( "eat_food" ); gid ) {
        guy.plan_for( *gid ).clear();
    }

    // Plan is cleared but failed targets persist.
    CHECK_FALSE( guy.plan_for( npc::need_goal_id::eat_food ).active() );
    CHECK_FALSE( guy.failed_targets_for( npc::need_goal_id::eat_food ).empty() );

    // Step 2: Remove the glass walls and recommit.  The NPC should
    // acquire the same food tile. Failed targets from step 1 persist
    // across the impossible dispatch, but the executor clears them
    // when all candidates are exhausted (one tick to flush). Manually
    // clear here to simulate the flush and test fresh retargeting.
    for( const point &d : {
             point::north, point::south, point::east, point::west,
             point::north_west, point::north_east, point::south_west, point::south_east
         } ) {
        here.ter_set( food_pos + d, ter_t_floor );
    }
    here.build_map_cache( 0 );

    guy.failed_targets_for( npc::need_goal_id::eat_food ).clear();
    guy.set_committed_goal_for_test( "eat_food" );
    guy.set_moves( 100 );
    result = guy.execute_need_goal( "eat_food" );
    CHECK( result == npc::need_result::progressed );
    CHECK( guy.plan_for( npc::need_goal_id::eat_food ).active() );
    CHECK( guy.plan_for( npc::need_goal_id::eat_food ).target == here.get_abs( food_pos ) );
}

// drink_water commitment lifecycle through npc::move().
TEST_CASE( "npc_drink_water_commitment_clears_when_unobtainable", "[npc][needs][water]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 10, 10, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    // Must exceed needs_water_badly threshold (520) so the commitment
    // doesn't clear via the "satisfied" path before the executor runs.
    guy.set_thirst( 600 );
    REQUIRE( guy.get_thirst() > 520 );

    map &here = get_map();
    here.build_map_cache( 0 );

    guy.set_committed_goal_for_test( "drink_water" );

    for( int turn = 0; turn < 5; ++turn ) {
        guy.set_moves( 100 );
        guy.move();
    }
    CHECK( guy.get_committed_goal() != "drink_water" );
}

// can_obtain_water should detect nearby water terrain sources.
TEST_CASE( "npc_can_obtain_water_predicate", "[npc][needs][water]" )
{
    clear_map_without_vision();
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_thirst( 600 );

    map &here = get_map();
    const tripoint_bub_ms adj = guy.pos_bub() + point::east;
    behavior::character_oracle_t oracle( &guy );

    SECTION( "fresh shallow water is obtainable" ) {
        here.ter_set( adj, ter_t_water_sh );
        here.build_map_cache( 0 );
        CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::running );
    }

    SECTION( "salt water is not obtainable" ) {
        here.ter_set( adj, ter_t_swater_sh );
        here.build_map_cache( 0 );
        CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::failure );
    }

    SECTION( "no water terrain nearby" ) {
        here.build_map_cache( 0 );
        CHECK( oracle.can_obtain_water( "" ) == behavior::status_t::failure );
    }
}

TEST_CASE( "npc_sleep_executor_contract", "[npc][needs][sleep]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();
    // spawn_npc can shift the map: place the player by the NPC so the beds below are
    // inside the follower's spacing
    get_player_character().setpos( here, guy.pos_bub() + tripoint( 2, 2, 0 ) );
    using need_source = npc_short_term_cache::need_source;

    SECTION( "current tile is valid: falls asleep here" ) {
        guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        // Wall off all adjacent tiles so the NPC can only sleep in place.
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( p != guy.pos_bub() ) {
                here.ter_set( p, ter_t_concrete_wall );
            }
        }
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "go_to_sleep" );
        CHECK( ( result == npc::need_result::progressed ||
                 result == npc::need_result::holding ) );
        CHECK( ( guy.has_effect( effect_sleep ) ||
                 guy.has_effect( effect_lying_down ) ) );
    }

    SECTION( "distant bed: moves toward it" ) {
        guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        const tripoint_bub_ms bed_pos = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.furn_set( bed_pos, furn_f_bed );
        here.build_map_cache( 0 );

        guy.set_ai_danger( 0 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "go_to_sleep" );
        CHECK( result == npc::need_result::progressed );
        CHECK( guy.get_sleep_plan().active() );
        CHECK( guy.get_sleep_plan().source_kind == need_source::sleep_spot );
    }

    SECTION( "at bed tile: falls asleep" ) {
        guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        here.furn_set( guy.pos_bub(), furn_f_bed );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "go_to_sleep" );
        CHECK( ( result == npc::need_result::progressed ||
                 result == npc::need_result::holding ) );
        CHECK( ( guy.has_effect( effect_sleep ) ||
                 guy.has_effect( effect_lying_down ) ) );
    }

    // lying_down test is a separate TEST_CASE below to avoid
    // effect_sleep leaking from other sections in the full suite.

    SECTION( "danger blocks distant movement: deferred" ) {
        guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        const tripoint_bub_ms bed_pos = guy.pos_bub() + tripoint( 4, 0, 0 );
        here.furn_set( bed_pos, furn_f_bed );
        here.build_map_cache( 0 );

        guy.set_ai_danger( NPC_DANGER_VERY_LOW + 1 );
        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "go_to_sleep" );
        CHECK( result == npc::need_result::deferred );
    }

    // No sleep-specific timeout test: find_sleep_candidates() always
    // includes the NPC's own tile, so blocked-progress is hard to
    // construct. The timeout branch is exercised through warmth/food/water
    // where unreachable targets are constructible.
}

// Standalone test for lying_down -> holding, isolated from the
// executor contract to avoid effect_sleep cross-section leakage.
TEST_CASE( "npc_sleep_lying_down_returns_holding", "[npc][needs][sleep]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_sleepiness( 300 );
    REQUIRE_FALSE( guy.has_effect( effect_sleep ) );
    // deferred=true so add_effect does not immediately process the
    // lying_down handler (which calls can_sleep -> fall_asleep).
    // Signature: (id, dur, permanent, intensity, force, deferred)
    guy.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
    REQUIRE_FALSE( guy.has_effect( effect_sleep ) );
    REQUIRE( guy.has_effect( effect_lying_down ) );

    guy.set_moves( 100 );
    npc::need_result result = guy.execute_need_goal( "go_to_sleep" );
    CHECK( result == npc::need_result::holding );
}

TEST_CASE( "npc_sleep_preemption", "[npc][needs][sleep]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.rules.set_flag( ally_rule::follow_close );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    map &here = get_map();
    get_player_character().setpos( here, guy.pos_bub() + tripoint( 2, 2, 0 ) );
    get_player_character().add_effect( effect_sleep, 2_hours );
    on_out_of_scope wake( [] {
        get_player_character().remove_effect( effect_sleep );
    } );

    // settling on a bed: stim makes the executor's roll fail, so it lies down
    here.furn_set( guy.pos_bub(), furn_f_bed );
    guy.set_sleepiness( 400 );
    guy.set_stim( 100 );
    guy.set_committed_goal_for_test( "go_to_sleep" );
    guy.set_moves( 100 );
    REQUIRE( guy.execute_need_goal( "go_to_sleep" ) == npc::need_result::holding );
    REQUIRE( guy.has_effect( effect_lying_down ) );
    // lying down now: drop the stimulant, which can bring on nausea and stop it drinking
    guy.set_stim( 0 );

    // extreme thirst with water at hand
    guy.set_thirst( 1100 );
    const item_group::ItemList water_items = item_group::items_from(
                Item_spawn_data_test_bottle_water, calendar::turn );
    guy.i_add( water_items.front() );

    run_npc_turn( guy );
    CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    CHECK_FALSE( guy.has_effect( effect_sleep ) );
    CHECK_FALSE( guy.get_sleep_plan().active() );
    CHECK( guy.get_committed_goal().empty() );
    // bottle is drunk as an activity, so water takes time to arrive
    run_npc_turns( guy, 30, []( const npc & n ) {
        return n.stomach.get_water() > 0_ml;
    } );
    CHECK( guy.stomach.get_water() > 0_ml );
}

// Foraging/harvesting NPCs must react to danger instead of blindly
// continuing the activity. The early-return optimization prevents BT
// re-evaluation (which would flood the backlog), but danger assessment
// must still interrupt.
TEST_CASE( "npc_forage_yields_to_danger", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );

    // clear_character teleports to (60,60). Reposition NPC and player
    // so follow_close / must_retreat doesn't suppress danger assessment.
    map &here = get_map();
    guy.setpos( here, tripoint_bub_ms{ 50, 50, 0 } );
    get_player_character().setpos( here, guy.pos_bub() + point::north );
    here.build_map_cache( 0 );

    SECTION( "foraging NPC continues in safety" ) {
        guy.assign_activity( forage_activity_actor( 1000 ) );
        REQUIRE( guy.activity.id() == ACT_FORAGE );

        guy.set_moves( 100 );
        guy.move();

        CHECK( guy.activity.id() == ACT_FORAGE );
    }

    SECTION( "foraging NPC cancels activity on real danger" ) {
        // mon_zombie_brute_shocker has diff 10, well above NPC_DANGER_VERY_LOW.
        const tripoint_bub_ms adj = guy.pos_bub() + point::east;
        spawn_test_monster( "mon_zombie_brute_shocker", adj );
        here.build_map_cache( 0 );
        guy.regen_ai_cache();
        REQUIRE( guy.get_ai_danger() > NPC_DANGER_VERY_LOW );

        guy.assign_activity( forage_activity_actor( 1000 ) );
        REQUIRE( guy.activity.id() == ACT_FORAGE );

        guy.set_moves( 100 );
        guy.move();

        CHECK( guy.activity.id() != ACT_FORAGE );
    }

    SECTION( "harvesting NPC cancels activity on real danger" ) {
        set_time( calendar::turn_zero + 2 * calendar::season_length() + 12_hours );
        const tripoint_bub_ms tree = guy.pos_bub() + point::east;
        here.ter_set( tree, ter_t_tree_apple );
        const tripoint_bub_ms adj = guy.pos_bub() + point::south;
        spawn_test_monster( "mon_zombie_brute_shocker", adj );
        here.build_map_cache( 0 );
        guy.regen_ai_cache();
        REQUIRE( guy.get_ai_danger() > NPC_DANGER_VERY_LOW );
        REQUIRE( here.is_harvestable( tree ) );

        guy.assign_activity( harvest_activity_actor( here.get_abs( tree ), false ) );
        REQUIRE( guy.activity.id() == ACT_HARVEST );

        guy.set_moves( 100 );
        guy.move();

        CHECK( guy.activity.id() != ACT_HARVEST );
    }
}

// none eaten on the spot
TEST_CASE( "npc_harvest_keeps_its_output_whatever_the_goal", "[npc][needs][forage]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 52, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 1000 );
    guy.set_hunger( 300 );
    guy.set_thirst( 0 );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    REQUIRE( guy.has_calorie_deficit() );

    SECTION( "NPC on eat_food goal: keeps it, eats nothing on the spot" ) {
        guy.set_committed_goal_for_test( "eat_food" );
        guy.set_moves( 200 );
        iexamine_helper::handle_harvest( guy, itype_sandwich_cheese_grilled, false );

        CHECK( guy.get_moves() == 200 );
        CHECK( guy.amount_of( itype_sandwich_cheese_grilled ) == 1 );
        CHECK( guy.stomach.get_calories() == 0 );
    }

    SECTION( "NPC on drink_water goal: a harvest that quenches nothing is kept" ) {
        guy.set_committed_goal_for_test( "drink_water" );
        guy.set_moves( 200 );
        const int moves_before = guy.get_moves();
        iexamine_helper::handle_harvest( guy, itype_sandwich_cheese_grilled, false );

        CHECK( guy.get_moves() == moves_before );
        CHECK( guy.amount_of( itype_sandwich_cheese_grilled ) == 1 );
    }

    SECTION( "NPC on generic work: food goes to inventory, not eaten" ) {
        // No committed goal (generic harvest job).
        guy.set_committed_goal_for_test( "" );
        guy.set_moves( 200 );
        const int moves_before = guy.get_moves();
        iexamine_helper::handle_harvest( guy, itype_sandwich_cheese_grilled, false );

        CHECK( guy.get_moves() == moves_before );
        CHECK( guy.amount_of( itype_sandwich_cheese_grilled ) == 1 );
    }

    SECTION( "NPC committed to camp_work: food goes to inventory" ) {
        guy.set_committed_goal_for_test( "camp_work" );
        guy.set_moves( 200 );
        const int moves_before = guy.get_moves();
        iexamine_helper::handle_harvest( guy, itype_sandwich_cheese_grilled, false );

        CHECK( guy.get_moves() == moves_before );
        CHECK( guy.amount_of( itype_sandwich_cheese_grilled ) == 1 );
    }
}

// cold guard uses temperature executor (including fire starting) not just wear_warmest_item()
TEST_CASE( "npc_guard_uses_temperature_executor", "[npc][needs][temperature][guard]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    map &here = get_map();
    // Player far away so the NPC doesn't try to follow.
    get_player_character().setpos( here, tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    // On-shift for NC_ROBOFAC_INTERCOM_DAY (shift is 6:00-18:00).
    calendar::turn = calendar::turn_zero + 10_hours;

    npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.set_all_parts_temp_cur( BODYTEMP_VERY_COLD );
    guy.set_sleepiness( 0 );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.regen_ai_cache();

    REQUIRE( guy.guard_pos.has_value() );
    REQUIRE( *guy.guard_pos == guy.pos_abs() );

    here.build_map_cache( 0 );

    SECTION( "cold guard with lighter starts fire" ) {
        const tripoint_bub_ms east = guy.pos_bub() + point::east;
        here.furn_set( east, furn_f_firering );
        here.build_map_cache( 0 );
        guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        guy.i_add( item( itype_2x4 ) );

        // Verify no warm clothing or shelter available.
        REQUIRE( guy.find_nearby_warm_clothing().empty() );
        REQUIRE( guy.find_nearby_shelters().empty() );
        REQUIRE( guy.find_fire_spot() == std::optional<tripoint_bub_ms>( east ) );

        // Run a move cycle. The guard path should use the warmth executor.
        guy.set_moves( 100 );
        guy.move();

        // Check that fire was started or fire-starting activity assigned.
        bool has_fire = false;
        for( const tripoint_bub_ms &p : here.points_in_radius( guy.pos_bub(), 1 ) ) {
            if( here.get_field( p, fd_fire ) ) {
                has_fire = true;
                break;
            }
        }
        CHECK( ( has_fire || guy.activity ) );
    }
}

// clear_committed_goal() must remove effect_lying_down when clearing
// a go_to_sleep commitment. Otherwise the effect handler keeps trying
// to put the NPC to sleep after the goal is gone.
TEST_CASE( "npc_clear_goal_removes_sleep_effects", "[npc][needs][sleep]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );

    SECTION( "clear_committed_goal removes effect_lying_down" ) {
        guy.set_committed_goal_for_test( "go_to_sleep" );
        guy.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
        REQUIRE( guy.has_effect( effect_lying_down ) );

        guy.clear_committed_goal();

        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
        CHECK( guy.get_committed_goal().empty() );
    }

    SECTION( "stop_guard clears sleep effects via clear_committed_goal" ) {
        guy.set_committed_goal_for_test( "go_to_sleep" );
        guy.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
        REQUIRE( guy.has_effect( effect_lying_down ) );

        talk_function::stop_guard( guy );

        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
        CHECK( guy.get_committed_goal().empty() );
    }

    SECTION( "non-sleep goal does not touch effects" ) {
        guy.set_committed_goal_for_test( "eat_food" );
        // Unrelated effect should not be removed.
        guy.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
        REQUIRE( guy.has_effect( effect_lying_down ) );

        guy.clear_committed_goal();

        CHECK( guy.has_effect( effect_lying_down ) );
    }
}

// Dialogue transitions must cancel in-progress self-care activities.
// The forage/harvest early return in npc::move() bypasses BT
// re-evaluation, so a new order would be ignored until the activity
// finishes unless clear_committed_goal() also cancels the activity.
TEST_CASE( "npc_clear_goal_cancels_self_care_activities", "[npc][needs]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );

    map &here = get_map();

    SECTION( "forage activity cancelled on goal clear" ) {
        guy.set_committed_goal_for_test( "eat_food" );
        guy.assign_activity( forage_activity_actor( 1000 ) );
        REQUIRE( guy.activity );
        REQUIRE( guy.activity.id() == ACT_FORAGE );

        guy.clear_committed_goal();

        CHECK_FALSE( guy.activity );
    }

    SECTION( "harvest activity cancelled on goal clear" ) {
        guy.set_committed_goal_for_test( "eat_food" );
        // Autumn so t_tree_apple is harvestable.
        set_time( calendar::turn_zero + 2 * calendar::season_length() + 12_hours );
        const tripoint_bub_ms tree = guy.pos_bub() + point::east;
        here.ter_set( tree, ter_t_tree_apple );
        here.build_map_cache( 0 );
        REQUIRE( here.is_harvestable( tree ) );
        guy.assign_activity( harvest_activity_actor( here.get_abs( tree ), false ) );
        REQUIRE( guy.activity );
        REQUIRE( guy.activity.id() == ACT_HARVEST );

        guy.clear_committed_goal();

        CHECK_FALSE( guy.activity );
    }

    SECTION( "fire-starting activity cancelled on goal clear" ) {
        guy.set_committed_goal_for_test( "regulate_temperature" );
        // Build a fire_start activity. The actor holds an item_location
        // into inventory; cancel_activity must handle cleanup.
        item &lighter = *guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        item_location tool_loc( guy, &lighter );
        const tripoint_bub_ms fire_pos = guy.pos_bub() + point::east;
        guy.assign_activity( fire_start_activity_actor(
                                 here.get_abs( fire_pos ), tool_loc, 5, 500 ) );
        REQUIRE( guy.activity );
        REQUIRE( guy.activity.id() == ACT_START_FIRE );

        guy.clear_committed_goal();

        CHECK_FALSE( guy.activity );
    }

    SECTION( "ending a pursuit ends only the activity it owns" ) {
        item &lighter = *guy.i_add( tool_with_ammo( itype_lighter, 20 ) );
        item_location tool_loc( guy, &lighter );
        const tripoint_bub_ms fire_pos = guy.pos_bub() + point::east;
        guy.assign_activity( fire_start_activity_actor(
                                 here.get_abs( fire_pos ), tool_loc, 5, 500 ) );
        REQUIRE( guy.activity.id() == ACT_START_FIRE );

        guy.end_need_pursuit( npc::need_goal_id::drink_water );
        CHECK( guy.activity.id() == ACT_START_FIRE );
        guy.end_need_pursuit( npc::need_goal_id::regulate_temperature );
        CHECK_FALSE( guy.activity );
    }

    SECTION( "unrelated activity preserved on goal clear" ) {
        guy.set_committed_goal_for_test( "eat_food" );
        guy.assign_activity( wait_activity_actor( 10_minutes ) );
        REQUIRE( guy.activity );

        guy.clear_committed_goal();

        CHECK( guy.activity );
    }
}

// Indoor warmth hold must have a timeout. Without one, an NPC indoors
// on a cold tile that never warms them will hold forever, suppressing
// follow/duty indefinitely.
TEST_CASE( "npc_temperature_indoor_hold_timeout", "[npc][needs][temperature]" )
{
    clear_map_without_vision();
    clear_avatar();
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms{ 50, 55, 0 } );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();

    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_thirst( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_VERY_COLD );
    guy.set_all_parts_temp_cur( BODYTEMP_VERY_COLD );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );

    map &here = get_map();

    // Put the NPC indoors with no warmth sources.
    here.ter_set( guy.pos_bub(), ter_t_floor );
    here.build_map_cache( 0 );

    SECTION( "indoor hold times out after threshold" ) {
        // Precondition: NPC is indoors, cold, no warmth candidates.
        REQUIRE( here.has_flag( ter_furn_flag::TFLAG_INDOORS, guy.pos_bub() ) );
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running );
        REQUIRE( guy.find_temperature_candidates().empty() );

        // First call should return holding.
        guy.set_moves( 100 );
        npc::need_result first = guy.execute_need_goal( "regulate_temperature" );
        REQUIRE( first == npc::need_result::holding );
        REQUIRE( guy.get_warmth_indoor_hold_turns() == 1 );

        // Run the executor repeatedly. It should hold for a while, then
        // give up and return impossible (threshold is 60 turns).
        npc::need_result last = first;
        int hold_count = 1;
        for( int turn = 1; turn < 80; ++turn ) {
            guy.set_moves( 100 );
            last = guy.execute_need_goal( "regulate_temperature" );
            if( last == npc::need_result::holding ) {
                hold_count++;
            }
            if( last == npc::need_result::impossible ) {
                break;
            }
        }
        CHECK( hold_count > 0 );
        CHECK( last == npc::need_result::impossible );
    }

    SECTION( "predicate returns failure after indoor hold timeout" ) {
        // Exhaust the indoor hold timeout (60 turns).
        for( int turn = 0; turn < 80; ++turn ) {
            guy.set_moves( 100 );
            npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
            if( result == npc::need_result::impossible ) {
                break;
            }
        }

        // The predicate should now return failure for the indoor case,
        // preventing the BT from immediately re-selecting regulate_temperature.
        behavior::character_oracle_t oracle( &guy );
        REQUIRE( oracle.needs_temperature_regulation( "" ) == behavior::status_t::running );
        CHECK( oracle.can_regulate_temperature( "" ) == behavior::status_t::failure );
    }

    SECTION( "real candidate resets indoor hold stagnation" ) {
        // Accumulate some indoor hold turns.
        for( int turn = 0; turn < 10; ++turn ) {
            guy.set_moves( 100 );
            guy.execute_need_goal( "regulate_temperature" );
        }

        // Place clothing. The executor should pursue it, resetting
        // the stagnation counter.
        const tripoint_bub_ms clothing = guy.pos_bub() + tripoint( 3, 0, 0 );
        here.add_item_or_charges( clothing, item( itype_sweater ) );
        here.build_map_cache( 0 );

        guy.set_moves( 100 );
        npc::need_result result = guy.execute_need_goal( "regulate_temperature" );
        CHECK( result == npc::need_result::progressed );

        // Counter should be reset. Remove the clothing and verify
        // indoor hold can run again from 0.
        here.i_clear( clothing );
        guy.clear_need_state( npc::need_goal_id::regulate_temperature );
        here.build_map_cache( 0 );

        int hold_count = 0;
        for( int turn = 0; turn < 5; ++turn ) {
            guy.set_moves( 100 );
            npc::need_result r = guy.execute_need_goal( "regulate_temperature" );
            if( r == npc::need_result::holding ) {
                hold_count++;
            }
        }
        CHECK( hold_count > 0 );
    }
}

TEST_CASE( "critical need and threat cross the real sleep scheduler gate",
           "[npc][npc_interaction_061][scheduler_sleep]" )
{
    const int mechanism = GENERATE( 0, 1, 2, 3, 4, 5, 6, 7, 8 );
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    override_option food( "NO_NPC_FOOD", "false" );
    get_player_character().camps.clear();
    get_player_character().setpos( get_map(), tripoint_bub_ms( 50, 55, 0 ) );
    get_weather().forced_temperature = 20_C;
    set_time_to_day();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_stored_kcal( 55000 );
    guy.set_hunger( 0 );
    guy.set_all_parts_temp_conv( BODYTEMP_NORM );
    guy.set_all_parts_temp_cur( BODYTEMP_NORM );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    guy.set_sleepiness( 400 );
    guy.set_thirst( 1100 );
    guy.i_add( item_group::items_from( Item_spawn_data_test_bottle_water ).front() );
    if( mechanism <= 2 ) {
        guy.set_committed_goal_for_test( "go_to_sleep" );
        auto &plan = guy.plan_for( npc::need_goal_id::go_to_sleep );
        plan.goal = "go_to_sleep";
        plan.last_result = npc::need_result::holding;
        guy.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
    } else if( mechanism == 3 || mechanism == 4 ) {
        guy.fall_asleep( 1_hours );
        if( mechanism == 4 ) {
            guy.add_effect( efftype_id( "narcosis" ), 1_hours );
        }
    } else if( mechanism == 5 ) {
        guy.add_effect( efftype_id( "npc_suspend" ), 1_hours );
    } else if( mechanism == 7 ) {
        guy.add_effect( efftype_id( "stunned" ), 20_turns );
    } else if( mechanism == 8 ) {
        guy.add_effect( efftype_id( "downed" ), 20_turns );
    }
    if( mechanism == 2 || mechanism == 3 || mechanism == 4 ) {
        spawn_test_monster( "mon_zombie_hulk", guy.pos_bub() + point::east );
    }
    get_map().build_map_cache( 0 );
    const int initial_thirst = guy.get_thirst();
    const auto initial_water = guy.stomach.get_water();
    const auto initial_position = guy.pos_abs();
    const int initial_hp = guy.get_hp();
    const auto id = guy.getID();
    const bool threat = mechanism >= 2 && mechanism <= 4;
    const bool drinking = !threat && mechanism != 5;
    bool started_drink = false;
    for( int step = 0; step < ( drinking ? 30 : 5 ); ++step ) {
        if( mechanism == 0 && step == 0 ) {
            guy.set_moves( 100 );
            guy.move();
        } else {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
        }
        // A killed NPC can be removed from the tracker during this pass.
        REQUIRE( g->find_npc( id ) == &guy );
        REQUIRE_FALSE( guy.is_dead() );
        started_drink |= guy.activity.id() == ACT_CONSUME;
        if( drinking && guy.stomach.get_water() > initial_water ) {
            break;
        }
        // Inspect the response to the first wound, before a second attack
        // can kill the subject and invalidate the reference.
        if( threat && guy.get_hp() < initial_hp &&
            ( mechanism != 2 || guy.pos_abs() != initial_position ) ) {
            break;
        }
    }
    INFO( "mechanism=" << mechanism << " thirst=" << guy.get_thirst() <<
          " goal=" << guy.get_committed_goal() << " asleep=" << guy.in_sleep_state() <<
          " lying=" << guy.has_effect( effect_lying_down ) << " moved=" <<
          ( guy.pos_abs() != initial_position ) << " hp=" << guy.get_hp() );
    // Both the direct executor and the scheduler now drink via ACT_CONSUME.
    // Measure both the water delivered and the change in thirst.
    // Lying down consults rest_interruption before sleep_settle_step, whereas
    // stun and downing can delay movement without making the actor asleep.
    if( drinking ) {
        CHECK( started_drink );
        CHECK( guy.stomach.get_water() > initial_water );
        CHECK( guy.get_thirst() < initial_thirst );
        CHECK_FALSE( guy.has_effect( effect_lying_down ) );
        CHECK_FALSE( guy.in_sleep_state() );
    } else if( mechanism == 5 ) {
        CHECK( guy.has_effect( efftype_id( "npc_suspend" ) ) );
        CHECK( guy.get_thirst() == initial_thirst );
        CHECK( guy.pos_abs() == initial_position );
    } else if( mechanism == 2 || mechanism == 3 ) {
        CHECK( guy.get_hp() < initial_hp );
        CHECK_FALSE( guy.in_sleep_state() );
        CHECK( guy.get_thirst() == initial_thirst );
        if( mechanism == 2 ) {
            CHECK( guy.pos_abs() != initial_position );
        }
    } else if( mechanism == 4 ) {
        CHECK( guy.get_hp() < initial_hp );
        CHECK( guy.has_effect( efftype_id( "narcosis" ) ) );
        CHECK( guy.in_sleep_state() );
        CHECK( guy.get_thirst() == initial_thirst );
        CHECK( guy.pos_abs() == initial_position );
    }
    CHECK_FALSE( guy.is_dead() );
    std::cout << "R061_SLEEP mechanism=" << mechanism << " thirst=" << guy.get_thirst()
              << " goal=" << guy.get_committed_goal() << " asleep=" << guy.in_sleep_state()
              << " lying=" << guy.has_effect( effect_lying_down ) << " moved="
              << ( guy.pos_abs() != initial_position ) << " hp=" << guy.get_hp() << '\n';
}

TEST_CASE( "scheduled duty enters actual effects and sleep motor boundary",
           "[npc][npc_interaction_061][scheduler_duty]" )
{
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    override_option no_food( "NO_NPC_FOOD", "true" );
    calendar::turn = calendar::turn_zero + 12_hours;
    npc &guy = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    guy.set_sleepiness( 100 );
    guy.fall_asleep( 1_hours );
    const bool forced = GENERATE( false, true );
    if( forced ) {
        guy.add_effect( efftype_id( "narcosis" ), 1_hours );
    }
    const auto initial = guy.pos_abs();
    calendar::turn += 10_seconds;
    process_monsters_and_npcs_turn_for_test();
    std::cout << "R061_DUTY forced=" << forced << " asleep=" << guy.in_sleep_state()
              << " narcosis=" << guy.has_effect( efftype_id( "narcosis" ) )
              << " moved=" << ( guy.pos_abs() != initial ) << '\n';
    CHECK_FALSE( guy.has_effect( effect_lying_down ) );
    if( forced ) {
        CHECK( guy.has_effect( efftype_id( "narcosis" ) ) );
    } else {
        CHECK_FALSE( guy.in_sleep_state() );
    }
}

TEST_CASE( "perceived player attack crosses ordinary bandit rest and scheduler",
           "[npc][npc_interaction_061][bandit_attack_sleep]" )
{
    // Ordinary local bandit faction actor, not an active assault operation or
    // an on-shift scheduled NPC. Rest subtypes remain distinct controls.
    const int condition = GENERATE( 0, 1, 2, 3, 4, 5 );
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    g->faction_manager_ptr->create_if_needed();
    override_option food( "NO_NPC_FOOD", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    set_time_to_day();
    get_weather().forced_temperature = 20_C;
    avatar &player = get_avatar();
    player.setpos( get_map(), tripoint_bub_ms( 50, 55, 0 ) );
    npc &bandit = spawn_npc( { 50, 50 }, "thug" );
    REQUIRE( bandit.is_active() );
    player.setpos( get_map(), tripoint_bub_ms( 130, 130, 0 ) );
    clear_character( bandit, true );
    bandit.set_hunger( 0 );
    bandit.set_thirst( 0 );
    bandit.set_stored_kcal( bandit.get_healthy_kcal() );
    bandit.set_all_parts_temp_conv( BODYTEMP_NORM );
    bandit.set_all_parts_temp_cur( BODYTEMP_NORM );
    bandit.set_sleepiness( condition == 1 ? 800 : condition == 5 ? 1100 : 400 );
    REQUIRE( bandit.guaranteed_hostile() );
    if( condition == 2 ) {
        bandit.set_committed_goal_for_test( "go_to_sleep" );
        bandit.add_effect( effect_lying_down, 30_minutes, false, 1, false, true );
    } else if( condition == 3 || condition == 4 ) {
        // Establish a voluntary safe rest using the real executor before the
        // attack. This is deliberately not "chose sleep while threatened".
        get_map().build_map_cache( 0 );
        for( int turn = 0; turn < 10 && !bandit.in_sleep_state(); ++turn ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
        }
        REQUIRE( bandit.in_sleep_state() );
        if( condition == 4 ) {
            bandit.add_effect( efftype_id( "narcosis" ), 1_hours );
            bandit.fall_asleep( 1_hours );
        }
    }
    const bool asleep_before_attack = bandit.has_effect( effect_sleep );
    const bool lying_before_attack = bandit.has_effect( effect_lying_down );
    player.setpos( get_map(), bandit.pos_bub() + point::south );
    get_map().invalidate_map_cache( 0 );
    get_map().build_map_cache( 0 );
    player.set_skill_level( skill_id( "melee" ), 8 );
    player.set_skill_level( skill_id( "unarmed" ), 8 );
    const int before_hp = bandit.get_hp();
    // Native melee invokes on_attacked and real damage. Bound retries only
    // establish a landed hit; misses are not credited as a wound.
    for( int attempt = 0; attempt < 5 && bandit.get_hp() == before_hp; ++attempt ) {
        player.set_moves( 100 );
        player.melee_attack( bandit, false );
    }
    REQUIRE( bandit.get_hp() < before_hp );
    REQUIRE_FALSE( bandit.is_dead() );
    const auto attack_position = bandit.pos_abs();
    const int player_hp = player.get_hp();
    // Existing selected-actor diagnostics witness the executor's actual action;
    // selection supplies no NPC order or perceived threat.
    const std::string trace_id = "r061-attack-" + std::to_string( condition );
    const auto trace_path = std::filesystem::temp_directory_path() /
                            ( trace_id + "-" + std::to_string( bandit.getID().get_value() ) + ".jsonl" );
    const std::map<std::string, std::string> trace_environment = {
        { "OPENCLAW_HARNESS_RAID_ACTOR_TRACE", trace_id },
        { "OPENCLAW_HARNESS_RUN_ID", trace_id },
        { "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", trace_id },
        { "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH", trace_path.string() },
        { "OPENCLAW_HARNESS_DECISION_TRACE_GROUP_ID", trace_id },
        { "OPENCLAW_HARNESS_DECISION_TRACE_NPC_IDS", std::to_string( bandit.getID().get_value() ) }
    };
    const auto set_environment = []( const std::string & key,
    const std::optional<std::string> &value ) {
#if defined( _WIN32 )
        _putenv_s( key.c_str(), value ? value->c_str() : "" );
#else
        if( value ) {
            setenv( key.c_str(), value->c_str(), 1 );
        } else {
            unsetenv( key.c_str() );
        }
#endif
    };
    std::map<std::string, std::optional<std::string>> old_environment;
    for( const auto &[key, value] : trace_environment ) {
        const char *previous = std::getenv( key.c_str() );
        old_environment[key] = previous ? std::optional<std::string>( previous ) : std::nullopt;
        set_environment( key, value );
    }
    std::filesystem::remove( trace_path );
    on_out_of_scope restore_trace( [&]() {
        raid_decision_trace::native_recorder().closeout();
        for( const auto &[key, value] : old_environment ) {
            set_environment( key, value );
        }
        std::filesystem::remove( trace_path );
    } );
    bool saw_enemy = false;
    bool sleep_during_threat = false;
    bool admitted_action = false;
    for( int turn = 0; turn < 5; ++turn ) {
        calendar::turn += 1_turns;
        const int prior_moves = bandit.get_moves();
        process_monsters_and_npcs_turn_for_test();
        admitted_action |= !bandit.in_sleep_state() &&
                           bandit.get_moves() < prior_moves + bandit.get_speed();
        saw_enemy |= bandit.is_enemy();
        sleep_during_threat |= bandit.in_sleep_state();
        std::cout << "R061_ATTACK_STEP condition=" << condition << " turn=" << turn
                  << " moves=" << bandit.get_moves() << " danger=" << bandit.get_ai_danger() << " enemy=" <<
                  bandit.is_enemy()
                  << " asleep=" << bandit.has_effect( effect_sleep )
                  << " lying=" << bandit.has_effect( effect_lying_down )
                  << " goal=" << bandit.get_committed_goal() << " hp=" << bandit.get_hp()
                  << " player_hp=" << player.get_hp() << '\n';
    }
    std::cout << "R061_ATTACK condition=" << condition
              << " before_sleep=" << asleep_before_attack << " before_lying=" << lying_before_attack
              << " after_sleep=" << bandit.in_sleep_state() << " enemy_seen=" << saw_enemy
              << " sleep_during=" << sleep_during_threat << " moved="
              << ( bandit.pos_abs() != attack_position ) << " player_damage="
              << ( player.get_hp() < player_hp ) << '\n';
    CHECK_FALSE( bandit.is_dead() );
    raid_decision_trace::native_recorder().closeout();
    std::ifstream trace_input( trace_path );
    bool executed = false;
    for( std::string line; std::getline( trace_input, line ); ) {
        JsonObject row = native_trace_value( line ).get_object();
        row.allow_omitted_members();
        if( row.get_string( "event" ) != "raid_actor_action" ) {
            continue;
        }
        REQUIRE( row.get_int( "npc_id" ) == bandit.getID().get_value() );
        executed |= row.get_string( "reason" ) == "execute_action";
        CHECK( row.get_string( "action" ) != "Sleep" );
        CHECK( row.get_bool( "target_visible" ) );
        JsonObject target = row.get_object( "target" );
        target.allow_omitted_members();
        CHECK( target.get_string( "type" ) == "avatar" );
        std::cout << "R061_ATTACK_ACTION condition=" << condition << ' ' << line << '\n';
    }
    if( condition == 4 ) {
        CHECK( bandit.has_effect( efftype_id( "narcosis" ) ) );
        CHECK( bandit.in_sleep_state() );
        CHECK_FALSE( admitted_action );
        CHECK_FALSE( executed );
    } else {
        CHECK( saw_enemy );
        CHECK_FALSE( sleep_during_threat );
        CHECK( admitted_action );
        CHECK( executed );
    }
}


TEST_CASE( "NPC admission covers the receiving map with one local owner",
           "[npc][local_admission_061]" )
{
    const bool alternate = GENERATE( false, true );
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    auto &world = overmap_buffer.global_state.bandit_live_world;
    const auto previous_world = world;
    world.clear();
    on_out_of_scope restore_world( [previous_world]() {
        overmap_buffer.global_state.bandit_live_world = previous_world;
    } );
    struct receiving_test_map : map {
        receiving_test_map() : map( 2, true ) {}
    };
    std::unique_ptr<map> remote;
    if( alternate ) {
        // The explicit-map caller (off-bubble explosions) cannot use player distance.
        // An even-sized map also requires an exact filter on the extra query submap.
        remote = std::make_unique<receiving_test_map>();
        remote->load( get_map().get_abs_sub() + point_rel_sm( 40, 40 ), false );
    }
    map &here = alternate ? *remote : get_map();
    swap_map receiving_map( here );
    const auto player = get_avatar().pos_abs();
    const int edge = here.getmapsize() * SEEX - 1;
    std::vector<shared_ptr_fast<npc>> actors;
    on_out_of_scope remove_actors( [&actors]() {
        for( const auto &actor : actors ) {
            g->remove_npc( actor->getID() );
            overmap_buffer.remove_npc( actor->getID() );
        }
    } );
    const auto add = [&]( const tripoint_bub_ms & position ) {
        auto actor = make_shared_fast<npc>();
        actor->normalize();
        actor->load_npc_template( npc_template_id( "test_talker" ) );
        actor->setID( g->assign_npc_id(), true );
        actor->spawn_at_precise( here.get_abs( position ) );
        if( here.inbounds( position ) ) {
            here.ter_set( position, ter_t_floor );
        }
        overmap_buffer.insert_npc( actor );
        actors.push_back( actor );
        return actor;
    };
    const std::vector<tripoint_bub_ms> eligible_positions = {
        { 0, 0, 0 }, { edge, 0, 0 }, { 0, edge, 0 }, { edge, edge, 0 },
        { 0, edge / 2, 0 }, { edge, edge / 2, 0 },
        { edge / 2, 0, -1 }, { edge / 2, edge, 1 }
    };
    for( const auto &position : eligible_positions ) {
        add( position );
    }
    // Admission does not erase real rest/incapacity: the scheduler still owns
    // whether these members can act. Ordinary sleep and narcosis stay distinct.
    actors[0]->add_effect( effect_sleep, 1_hours );
    actors[1]->add_effect( effect_sleep, 1_hours );
    actors[1]->add_effect( effect_narcosis, 1_hours );
    const auto outside_x = add( { edge + 1, 3, 0 } );
    const auto outside_y = add( { 3, edge + 1, 0 } );
    const auto outside_z = add( { 4, 4, OVERMAP_HEIGHT + 1 } );
    const auto companion = add( { 6, 6, 0 } );
    mission_id mission;
    mission.id = Scavenging_Patrol_Job;
    companion->set_companion_mission( companion->pos_abs_omt(), "test", mission );
    const auto abstract = add( { 7, 7, 0 } );
    bandit_live_world::site_record site;
    site.site_id = "admission-test";
    site.active_outing.activity_id = "abstract-owner";
    site.active_outing.generation = 1;
    site.active_outing.kind = bandit_live_world::outing_kind::structural_sortie;
    site.active_outing.owner = bandit_live_world::simulation_owner::abstract;
    site.active_outing.actor_route_waypoint = 0;
    site.active_outing.member_ids = { abstract->getID() };
    world.sites.push_back( site );
    std::vector<tripoint_abs_ms> before;
    for( const auto &actor : actors ) {
        before.push_back( actor->pos_abs() );
    }
    for( int repeat = 0; repeat < 3; ++repeat ) {
        if( alternate || repeat % 2 ) {
            g->load_npcs( &here );
        } else {
            g->load_npcs();
        }
        for( size_t i = 0; i < actors.size(); ++i ) {
            INFO( "actor " << i << " at " << before[i] << " alternate " << alternate );
            CHECK( actors[i]->pos_abs() == before[i] );
            int count = 0;
            for( const npc &active : g->all_npcs() ) {
                count += active.getID() == actors[i]->getID();
            }
            CHECK( count == ( i < eligible_positions.size() ? 1 : 0 ) );
        }
        CHECK( actors[0]->has_effect( effect_sleep ) );
        CHECK( actors[1]->has_effect( effect_sleep ) );
        CHECK( actors[1]->has_effect( effect_narcosis ) );
        CHECK( get_avatar().pos_abs() == player );
    }
    // Partial admission is honest: one actor outside stays unowned locally;
    // its inbounds peer is admitted, with no move into the map as a workaround.
    CHECK_FALSE( outside_x->is_active() );
    CHECK_FALSE( outside_y->is_active() );
    CHECK_FALSE( outside_z->is_active() );
    CHECK_FALSE( companion->is_active() );
    CHECK_FALSE( abstract->is_active() );
}


TEST_CASE( "generated bandit home camp threat crosses real rest and scheduler",
           "[npc][camp_defense_sleep_062]" )
{
    // A declared home-camp fixture, created by the production roster generator.
    // The pending decision only exposes the existing generation seam; this
    // test supplies no report, outside operation, alarm recipient or AI order.
    const std::string condition = GENERATE( std::string( "day_awake" ),
                                            std::string( "night_awake" ),
                                            std::string( "night_prior_rest" ),
                                            std::string( "night_narcosis" ),
                                            std::string( "night_exhausted" ),
                                            std::string( "night_occluded_alarm" ),
                                            std::string( "night_prior_lying" ) );
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    sounds::reset_sounds();
    const auto previous_world = overmap_buffer.global_state.bandit_live_world;
    const auto previous_turn = calendar::turn;
    on_out_of_scope restore_world( [previous_world, previous_turn]() {
        clear_npcs();
        sounds::reset_sounds();
        overmap_buffer.global_state.bandit_live_world = previous_world;
        calendar::turn = previous_turn;
    } );
    auto &world = overmap_buffer.global_state.bandit_live_world;
    world.clear();
    override_option food( "NO_NPC_FOOD", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    g->faction_manager_ptr->create_if_needed();
    set_time_to_day();
    calendar::turn = calendar::turn_zero + 1_days +
                     ( condition == "day_awake" ? 12_hours : 23_hours );
    get_weather().forced_temperature = 20_C;
    map &here = get_map();
    avatar &player = get_avatar();
    const tripoint_abs_omt home = project_to<coords::omt>(
                                      here.get_abs( tripoint_bub_ms( 60, 60, 0 ) ) );
    const auto lookup = [home]( const tripoint_abs_omt & p ) -> std::optional<std::string> {
        return p == home ? std::optional<std::string>( "bandit_camp" ) : std::nullopt;
    };
    REQUIRE( bandit_live_world::register_abstract_site( world,
             bandit_live_world::anchor_source_kind::overmap_special, "bandit_camp",
             home, lookup, 2 ) );
    auto &site = world.sites.front();
    site.camp_decision.state = bandit_live_world::camp_decision_state::report_awaiting_assessment;
    REQUIRE( materialize_live_bandit_response_members_for_test( site.site_id ) == 2 );
    site.camp_decision = {};
    REQUIRE_FALSE( site.active_outing.is_active() );
    REQUIRE_FALSE( site.active_hostile_operation.is_active() );
    REQUIRE( site.members.size() == 2 );
    std::vector<shared_ptr_fast<npc>> actors;
    for( const auto &member : site.members ) {
        auto actor = overmap_buffer.find_npc( member.npc_id );
        REQUIRE( actor );
        REQUIRE( member.state == bandit_live_world::member_state::at_home );
        REQUIRE( actor->pos_abs_omt() == home );
        REQUIRE( actor->myclass == npc_class_id( "NC_SCAVENGER" ) );
        CHECK( actor->myclass->get_work_hours() == std::make_pair( 0, 24 ) );
        CHECK_FALSE( actor->assigned_camp );
        CHECK_FALSE( actor->has_companion_mission() );
        actor->set_hunger( 0 );
        actor->set_thirst( 0 );
        actor->set_stored_kcal( actor->get_healthy_kcal() );
        actor->set_all_parts_temp_conv( BODYTEMP_NORM );
        actor->set_all_parts_temp_cur( BODYTEMP_NORM );
        actor->set_sleepiness( condition == "night_exhausted" ? 1100 : 400 );
        here.ter_set( here.get_bub( actor->pos_abs() ), ter_id( "t_floor" ) );
        actors.push_back( actor );
    }
    npc &defender = *actors.front();
    player.setpos( here, tripoint_bub_ms( 130, 130, 0 ) );
    g->load_npcs();
    REQUIRE( defender.is_active() );
    REQUIRE( actors.back()->is_active() );
    here.build_map_cache( 0 );
    const bool prior_rest = condition == "night_prior_rest" || condition == "night_narcosis";
    if( prior_rest ) {
        // Let the ordinary needs executor select rest while no threat is seen.
        for( int turn = 0; turn < 60 && !defender.in_sleep_state(); ++turn ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
        }
        REQUIRE( defender.in_sleep_state() );
    } else if( condition == "night_prior_lying" ) {
        // Declared prior lying, distinct from choosing bedtime during attack.
        defender.add_effect( effect_lying_down, 30_minutes );
    }
    if( condition == "night_narcosis" ) {
        defender.add_effect( efftype_id( "narcosis" ), 10_turns );
        defender.fall_asleep( 10_turns );
    }
    const bool asleep_before = defender.has_effect( effect_sleep );
    const bool lying_before = defender.has_effect( effect_lying_down );
    const auto before_position = defender.pos_abs();
    const auto camp_peer_before = actors.back()->pos_abs();
    const bool peer_sleep_before = actors.back()->in_sleep_state();
    std::string ids = std::to_string( defender.getID().get_value() ) + "," +
                      std::to_string( actors.back()->getID().get_value() );
    const std::string trace_id = "r062-" + condition;
    const char *evidence_dir = std::getenv( "R062_EVIDENCE_DIR" );
    const auto trace_path = ( evidence_dir ? std::filesystem::path( evidence_dir ) :
                              std::filesystem::temp_directory_path() ) /
                            ( trace_id + ".jsonl" );
    const std::map<std::string, std::string> environment = {
        { "OPENCLAW_HARNESS_RAID_ACTOR_TRACE", trace_id },
        { "OPENCLAW_HARNESS_RUN_ID", trace_id },
        { "OPENCLAW_HARNESS_SEMANTIC_RUN_ID", trace_id },
        { "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH", trace_path.string() },
        { "OPENCLAW_HARNESS_DECISION_TRACE_GROUP_ID", trace_id },
        { "OPENCLAW_HARNESS_DECISION_TRACE_NPC_IDS", ids }
    };
    std::map<std::string, std::optional<std::string>> old_environment;
    const auto set_environment = []( const std::string & key,
    const std::optional<std::string> &value ) {
#if defined( _WIN32 )
        _putenv_s( key.c_str(), value ? value->c_str() : "" );
#else
        if( value ) {
            setenv( key.c_str(), value->c_str(), 1 );
        } else {
            unsetenv( key.c_str() );
        }
#endif
    };
    for( const auto &[key, value] : environment ) {
        const char *old = std::getenv( key.c_str() );
        old_environment[key] = old ? std::optional<std::string>( old ) : std::nullopt;
        set_environment( key, value );
    }
    std::filesystem::remove( trace_path );
    on_out_of_scope restore_trace( [&]() {
        raid_decision_trace::native_recorder().closeout();
        for( const auto &[key, value] : old_environment ) {
            set_environment( key, value );
        }
        if( !evidence_dir ) {
            std::filesystem::remove( trace_path );
        }
    } );
    const bool occluded = condition == "night_occluded_alarm";
    if( occluded ) {
        // Attack noise outside a solid enclosure: membership is not perception.
        const auto peer = actors.back()->pos_bub();
        for( const auto &p : here.points_in_radius( peer, 1 ) ) {
            if( p != peer ) {
                here.ter_set( p, ter_id( "t_wall" ) );
            }
        }
    }
    player.setpos( here, defender.pos_bub() + point::south );
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0 );
    REQUIRE( defender.guaranteed_hostile() );
    player.set_skill_level( skill_id( "melee" ), 8 );
    // Generated defenders can block all five unarmed hits. Use a real
    // equipped attack to establish the required injury before measuring wake.
    player.set_wielded_item( item( itype_bat ) );
    player.set_skill_level( skill_id( "bashing" ), 8 );
    const int hp_before = defender.get_hp();
    for( int hit = 0; hit < 5 && defender.get_hp() == hp_before; ++hit ) {
        player.set_moves( 100 );
        player.melee_attack( defender, false );
    }
    REQUIRE( defender.get_hp() < hp_before );
    REQUIRE_FALSE( defender.is_dead() );
    const int player_hp_before = player.get_hp();
    bool saw_player = false;
    bool danger = false;
    bool acting = false;
    bool sleep_after_attack = false;
    bool resumed = false;
    bool forced_sleep_retained = false;
    bool unseen_peer_slept = false;
    bool peer_resumed = false;
    for( int step = 0; step < 30 && !defender.is_dead() && !player.is_dead_state(); ++step ) {
        // do_turn delivers NPC sound before monmove; the smaller motor seam
        // alone does not deliver that stage. The alarm is declared test input,
        // not an invented shared bandit alarm state.
        if( occluded && step == 12 ) {
            const auto peer = actors.back()->pos_bub();
            for( const auto &p : here.points_in_radius( peer, 1 ) ) {
                here.ter_set( p, ter_id( "t_floor" ) );
            }
            here.invalidate_map_cache( 0 );
            here.build_map_cache( 0 );
        }
        if( step == 0 || ( ( condition == "night_narcosis" || occluded ) && step == 12 ) ) {
            sounds::sound( player.pos_bub(), 100, sounds::sound_t::alarm, "camp attack test alarm" );
        }
        for( npc &actor : g->all_npcs() ) {
            sounds::process_sound_markers( &actor );
        }
        sounds::reset_sounds();
        calendar::turn += 1_turns;
        const int moves = defender.get_moves();
        process_monsters_and_npcs_turn_for_test();
        saw_player |= defender.sees( here, player );
        danger |= defender.get_ai_danger() > 0;
        acting |= !defender.in_sleep_state() && defender.get_moves() < moves + defender.get_speed();
        sleep_after_attack |= defender.in_sleep_state();
        if( defender.has_effect( efftype_id( "narcosis" ) ) ) {
            CHECK( defender.in_sleep_state() );
            forced_sleep_retained = true;
        } else if( condition != "night_narcosis" ) {
            CHECK_FALSE( defender.in_sleep_state() );
        }
        if( occluded && step < 12 ) {
            CHECK_FALSE( actors.back()->sees( here, player ) );
            CHECK( actors.back()->get_ai_danger() == 0 );
            unseen_peer_slept |= actors.back()->in_sleep_state();
        } else if( occluded && actors.back()->sees( here, player ) &&
                   actors.back()->get_ai_danger() > 0 ) {
            CHECK_FALSE( actors.back()->in_sleep_state() );
            peer_resumed = true;
        }
        resumed |= step >= 12 && !defender.in_sleep_state() &&
                   defender.get_moves() < moves + defender.get_speed();
        std::cout << "R062_CAMP_STEP condition=" << condition << " step=" << step
                  << " id=" << defender.getID().get_value() << " hp=" << defender.get_hp()
                  << " position=" << defender.pos_abs().to_string()
                  << " asleep=" << defender.has_effect( effect_sleep )
                  << " lying=" << defender.has_effect( effect_lying_down )
                  << " narcosis=" << defender.has_effect( efftype_id( "narcosis" ) )
                  << " seen=" << defender.sees( here, player ) << " danger=" << defender.get_ai_danger()
                  << " goal=" << defender.get_committed_goal()
                  << " peer_sleep=" << actors.back()->in_sleep_state()
                  << " peer_seen=" << actors.back()->sees( here, player ) << '\n';
        // Stop at the observed retaliation/resumption boundary. Continuing
        // until this bare test world's avatar dies exercises unrelated death
        // UI/world cleanup rather than camp sleep or alarm admission.
        if( saw_player && danger && acting && player.get_hp() < player_hp_before &&
            ( condition != "night_narcosis" || resumed ) &&
            ( !occluded || peer_resumed ) ) {
            break;
        }
    }
    raid_decision_trace::native_recorder().closeout();
    int actions = 0;
    int voluntary_sleep_actions = 0;
    int visible_target_actions = 0;
    int defender_retaliation_damage = 0;
    std::ifstream trace( trace_path );
    for( std::string line; std::getline( trace, line ); ) {
        const JsonObject row = native_trace_value( line ).get_object();
        row.allow_omitted_members();
        if( row.get_string( "event" ) == "raid_actor_damage" ) {
            const JsonObject source = row.get_object( "source" );
            const JsonObject victim = row.get_object( "victim" );
            source.allow_omitted_members();
            victim.allow_omitted_members();
            if( source.get_string( "type" ) == "npc" &&
                source.get_int( "id" ) == defender.getID().get_value() &&
                victim.get_string( "type" ) == "avatar" ) {
                defender_retaliation_damage += row.get_int( "applied_damage" );
            }
        }
        if( row.get_string( "event" ) == "raid_actor_action" &&
            row.get_int( "npc_id" ) == defender.getID().get_value() ) {
            ++actions;
            voluntary_sleep_actions += row.get_string( "action" ) == "Sleep";
            visible_target_actions += row.get_bool( "target_visible" );
        }
    }
    std::cout << "R062_CAMP_RESULT condition=" << condition << " home=" << home.to_string()
              << " before_sleep=" << asleep_before << " before_lying=" << lying_before
              << " saw_player=" << saw_player << " danger=" << danger << " acting=" << acting
              << " sleep_after=" << sleep_after_attack << " resumed=" << resumed
              << " moved=" << ( defender.pos_abs() != before_position )
              << " peer_moved=" << ( actors.back()->pos_abs() != camp_peer_before )
              << " player_damage=" << ( player.get_hp() < player_hp_before )
              << " actions=" << actions << " visible_target_actions=" << visible_target_actions
              << " Sleep_actions=" << voluntary_sleep_actions
              << " peer_sleep_before=" << peer_sleep_before
              << " unseen_peer_slept=" << unseen_peer_slept << " peer_resumed=" << peer_resumed << '\n';
    CHECK( saw_player );
    CHECK( danger );
    CHECK( acting );
    CHECK( actions > 0 );
    CHECK( visible_target_actions > 0 );
    CHECK( defender_retaliation_damage > 0 );
    CHECK( voluntary_sleep_actions == 0 );
    CHECK_FALSE( site.active_outing.is_active() );
    CHECK_FALSE( site.active_hostile_operation.is_active() );
    if( occluded ) {
        CHECK_FALSE( peer_sleep_before );
        // Original pre-alert product chose rest here; exact received alarm
        // now keeps an ordinary occluded home peer ready without enemy sight.
        CHECK_FALSE( unseen_peer_slept );
        CHECK( peer_resumed );
    }
    if( condition == "night_narcosis" ) {
        CHECK( sleep_after_attack );
        CHECK( forced_sleep_retained );
        CHECK( resumed );
    }
}


TEST_CASE( "actual day and night class duties switch rest through the local scheduler",
           "[npc][camp_defense_sleep_062][schedule_boundary_062]" )
{
    // These are actual scheduled classes, kept separate from home bandits,
    // whose generated NC_SCAVENGER class has no work-hour shift.
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    const auto previous_turn = calendar::turn;
    on_out_of_scope restore_turn( [previous_turn]() {
        clear_npcs();
        calendar::turn = previous_turn;
    } );
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    calendar::turn = calendar::turn_zero + 1_days + 17_hours + 59_minutes + 40_seconds;
    get_avatar().setpos( get_map(), tripoint_bub_ms( 50, 50, -2 ) );
    npc &day = spawn_scheduled_npc( { 50, 50 }, NC_ROBOFAC_INTERCOM_DAY );
    npc &night = spawn_scheduled_npc( { 60, 50 }, NC_ROBOFAC_INTERCOM_NIGHT );
    day.set_sleepiness( 100 );
    night.set_sleepiness( 100 );
    const auto day_post = day.pos_abs();
    const auto night_post = night.pos_abs();
    bool off_shift_night_rest = false;
    bool off_shift_day_rest = false;
    bool on_shift_night_wake = false;
    for( int step = 0; step < 60; ++step ) {
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
        if( to_hours<int>( time_past_midnight( calendar::turn ) ) == 17 ) {
            CHECK_FALSE( day.in_sleep_state() );
            off_shift_night_rest |= night.in_sleep_state();
        } else {
            off_shift_day_rest |= day.in_sleep_state();
            on_shift_night_wake |= !night.in_sleep_state();
        }
    }
    CHECK( off_shift_night_rest );
    CHECK( off_shift_day_rest );
    CHECK( on_shift_night_wake );
    CHECK_FALSE( night.in_sleep_state() );
    CHECK( day.pos_abs() == day_post );
    CHECK( night.pos_abs() == night_post );
    std::cout << "R062_SCHEDULE off_shift_night_rest=" << off_shift_night_rest
              << " off_shift_day_rest=" << off_shift_day_rest
              << " on_shift_night_wake=" << on_shift_night_wake << '\n';
}

TEST_CASE( "existing patrol alarm admits sleeping workers to actual local response",
           "[npc][patrol_alarm_scheduler_062]" )
{
    const std::string condition = GENERATE( std::string( "awake" ),
                                            std::string( "ordinary_sleep" ),
                                            std::string( "narcosis" ),
                                            std::string( "suspend" ) );
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    zone_manager::get_manager().clear();
    const auto previous_turn = calendar::turn;
    map &here = get_map();
    calendar::turn = calendar::turn_zero + 1_days + 12_hours;
    get_weather().forced_temperature = 20_C;
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    g->faction_manager_ptr->create_if_needed();
    const tripoint_abs_ms post = here.get_abs( tripoint_bub_ms( 60, 60, 0 ) );
    const tripoint_abs_omt camp_omt = project_to<coords::omt>( post );
    REQUIRE_FALSE( overmap_buffer.has_camp( camp_omt ) );
    overmap_buffer.add_camp( basecamp( "R062 patrol alarm", camp_omt ) );
    on_out_of_scope restore( [previous_turn, camp_omt]() {
        clear_npcs();
        zone_manager::get_manager().clear();
        overmap_buffer.remove_camp( camp_omt.xy() );
        calendar::turn = previous_turn;
    } );
    auto camp_ptr = overmap_buffer.find_camp( camp_omt.xy() );
    REQUIRE( camp_ptr );
    basecamp &camp = **camp_ptr;
    camp.set_owner( your_fac );
    camp.set_bb_pos( post );
    mapgen_place_zone( post, post + point::east, zone_type_id( "CAMP_PATROL" ),
                       your_fac, {}, "R062 patrol post" );
    get_avatar().setpos( here, tripoint_bub_ms( 100, 100, -2 ) );
    npc &first = spawn_npc( { 45, 50 }, "test_talker" );
    npc &second = spawn_npc( { 46, 50 }, "test_talker" );
    const std::vector<npc *> workers = { &first, &second };
    for( npc *worker : workers ) {
        clear_character( *worker, true );
        // clear_character resets position; establish declared initial geometry
        // before measuring any alarm or production motion.
        worker->setpos( here, tripoint_bub_ms( worker == &first ? 45 : 46, 50, 0 ) );
        worker->set_fac( faction_your_followers );
        worker->set_attitude( NPCATT_NULL );
        worker->set_mission( NPC_MISSION_CAMP_RESIDENT );
        REQUIRE( worker->is_active() );
        worker->set_sleepiness( 400 );
        REQUIRE( worker->job.set_task_priority( activity_id( "ACT_CAMP_PATROL" ), 10 ) );
        camp.add_assignee( worker->getID() );
        REQUIRE( worker->assigned_camp == camp_omt );
        if( condition != "awake" ) {
            worker->fall_asleep( 1_hours );
        }
        if( condition == "narcosis" ) {
            worker->add_effect( efftype_id( "narcosis" ), 1_hours );
        } else if( condition == "suspend" ) {
            worker->add_effect( efftype_id( "npc_suspend" ), 1_hours );
        }
    }
    const auto first_position = first.pos_abs();
    const auto second_position = second.pos_abs();
    const camp_patrol_shift_plan *normal = camp.get_current_patrol_shift_plan();
    REQUIRE( normal );
    REQUIRE( normal->roster.size() == 1 );
    REQUIRE( camp.raise_patrol_alarm( first.getID(), 30_seconds ) );
    const camp_patrol_shift_plan *alarm = camp.get_current_patrol_shift_plan();
    REQUIRE( alarm );
    CHECK( alarm->roster.size() == 2 );
    for( int step = 0; step < 8; ++step ) {
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
    }
    const bool automatic_first_sleep = first.in_sleep_state();
    const bool automatic_second_sleep = second.in_sleep_state();
    // Query the actual runtime/order writer after observing automatic admission.
    // This grants no target knowledge and does not clear an effect.
    for( npc *worker : workers ) {
        REQUIRE( camp.get_current_patrol_runtime( worker->getID(), calendar::turn ) );
        REQUIRE( worker->has_camp_patrol_order() );
    }
    for( int step = 0; step < 8; ++step ) {
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
    }
    const bool first_moved = first.pos_abs() != first_position;
    const bool second_moved = second.pos_abs() != second_position;
    std::cout << "R062_PATROL_ALARM condition=" << condition
              << " first_id=" << first.getID().get_value()
              << " second_id=" << second.getID().get_value()
              << " automatic_sleep=" << automatic_first_sleep << ',' << automatic_second_sleep
              << " ordered_sleep=" << first.in_sleep_state() << ',' << second.in_sleep_state()
              << " moved=" << first_moved << ',' << second_moved
              << " first_pos=" << first.pos_abs().to_string()
              << " second_pos=" << second.pos_abs().to_string() << '\n';
    if( condition == "awake" || condition == "ordinary_sleep" ) {
        // Owner's desired behavior: roster membership alone is insufficient.
        CHECK_FALSE( first.in_sleep_state() );
        CHECK_FALSE( second.in_sleep_state() );
        CHECK( first_moved );
        CHECK( second_moved );
    } else {
        CHECK( first.in_sleep_state() );
        CHECK( second.in_sleep_state() );
        CHECK_FALSE( first_moved );
        CHECK_FALSE( second_moved );
        for( npc *worker : workers ) {
            CHECK( worker->has_effect( efftype_id( condition == "narcosis" ?
                                                   "narcosis" : "npc_suspend" ) ) );
        }
    }
    for( int step = 0; step < 50; ++step ) {
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
    }
    CHECK_FALSE( camp.is_patrol_alarm_active() );
    const camp_patrol_shift_plan *expired = camp.get_current_patrol_shift_plan();
    REQUIRE( expired );
    CHECK( expired->roster.size() == 1 );
    std::cout << "R062_PATROL_EXPIRED condition=" << condition
              << " sleep=" << first.in_sleep_state() << ',' << second.in_sleep_state()
              << " roster=" << expired->roster.size() << '\n';
}

namespace
{
// Declared local geometry; membership and NPC templates come from the actual
// hostile-site roster generator. No player basecamp or fabricated target order.
class r062_alarm_scene
{
        bandit_live_world::world_state old_world = overmap_buffer.global_state.bandit_live_world;
        time_point old_turn = calendar::turn;
    public:
        std::string site_id;
        std::vector<shared_ptr_fast<npc>> actors;
        r062_alarm_scene( bool cannibal ) {
            clear_map_without_vision();
            clear_avatar();
            clear_npcs();
            sounds::reset_sounds();
            auto &world = overmap_buffer.global_state.bandit_live_world;
            world.clear();
            calendar::turn = calendar::turn_zero + 1_days + 23_hours;
            get_weather().forced_temperature = 20_C;
            g->faction_manager_ptr->create_if_needed();
            map &here = get_map();
            const auto home = project_to<coords::omt>( here.get_abs( tripoint_bub_ms( 60, 60, 0 ) ) );
            const std::string kind = cannibal ? "cannibal_camp" : "bandit_camp";
            const auto lookup = [home, kind]( const tripoint_abs_omt & p ) -> std::optional<std::string> {
                return p == home ? std::optional<std::string>( kind ) : std::nullopt;
            };
            REQUIRE( bandit_live_world::register_abstract_site( world,
                     bandit_live_world::anchor_source_kind::overmap_special, kind, home, lookup, 2 ) );
            site_id = world.sites.front().site_id;
            const bool authored = bandit_live_world::has_authored_camp_slots( kind );
            if( authored ) {
                // This column is already loaded. Its fixed residents belong to
                // mapgen, so the abstract allocator cannot create them again.
                const oter_id original = overmap_buffer.ter( home );
                on_out_of_scope restore_terrain( [&]() {
                    overmap_buffer.ter_set( home, original );
                } );
                const oter_str_id terrain( kind + "_1_north" );
                REQUIRE( terrain.is_valid() );
                overmap_buffer.ter_set( home, terrain.id() );
                const auto slots = fixed_mapgen_npc_spawns( home );
                REQUIRE( slots.size() >= 2 );
                for( size_t i = 0; i < 2; ++i ) {
                    const auto &[position, role] = slots[i];
                    REQUIRE( here.inbounds( position ) );
                    const character_id id = here.place_npc( here.get_bub( position ).xy(), role );
                    REQUIRE( bandit_live_world::claim_tracked_spawn( world, role.str(), id,
                             position, kind, std::nullopt, lookup ) );
                }
            }
            REQUIRE( world.sites.size() == 1 );
            auto &site = world.sites.front();
            REQUIRE( site.site_id == site_id );
            site.camp_decision.state = bandit_live_world::camp_decision_state::report_awaiting_assessment;
            REQUIRE( materialize_live_bandit_response_members_for_test( site_id ) == ( authored ? 0 : 2 ) );
            REQUIRE( site.roster().valid );
            REQUIRE( site.members.size() == 2 );
            REQUIRE( site.members[0].npc_id != site.members[1].npc_id );
            site.camp_decision = {};
            for( const auto &member : site.members ) {
                auto actor = overmap_buffer.find_npc( member.npc_id );
                REQUIRE( actor );
                REQUIRE( member.state == bandit_live_world::member_state::at_home );
                clear_character( *actor, true );
                actor->setpos( here, tripoint_bub_ms( 60, actors.empty() ? 60 : 68, 0 ) );
                actor->set_sleepiness( 0 );
                actor->personality.bravery = 10;
                actor->personality.aggression = 0;
                actor->set_attitude( NPCATT_NULL );
                actor->remove_weapon();
                actors.push_back( actor );
            }
            get_avatar().setpos( here, tripoint_bub_ms( 100, 100, -2 ) );
            // Sight obstruction with a real open route around either end.
            for( int x = 55; x <= 65; ++x ) {
                here.ter_set( tripoint_bub_ms( x, 64, 0 ), ter_id( "t_wall" ) );
            }
            for( const auto &p : here.points_on_zlevel( 0 ) ) {
                if( p.y() != 64 || p.x() < 55 || p.x() > 65 ) {
                    here.ter_set( p, ter_id( "t_floor" ) );
                }
            }
            g->load_npcs();
            here.invalidate_map_cache( 0 );
            here.build_map_cache( 0 );
            REQUIRE( actors[0]->is_active() );
            REQUIRE( actors[1]->is_active() );
        }
        ~r062_alarm_scene() {
            clear_npcs();
            g->clear_zombies();
            sounds::reset_sounds();
            overmap_buffer.global_state.bandit_live_world = old_world;
            calendar::turn = old_turn;
        }
        void step() {
            for( npc &actor : g->all_npcs() ) {
                sounds::process_sound_markers( &actor );
            }
            sounds::reset_sounds();
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
        }
        void attack() {
            avatar &player = get_avatar();
            player.setpos( get_map(), actors[0]->pos_bub() + point::north );
            player.set_skill_level( skill_id( "melee" ), 8 );
            player.set_skill_level( skill_id( "unarmed" ), 8 );
            const int hp = actors[0]->get_hp();
            for( int hit = 0; hit < 5 && actors[0]->get_hp() == hp; ++hit ) {
                player.set_moves( 100 );
                player.melee_attack( *actors[0], false );
            }
            REQUIRE( actors[0]->get_hp() < hp );
            REQUIRE_FALSE( actors[0]->is_dead() );
        }
};
}

TEST_CASE( "generated home defenders hear an exact unit attack before sleep admission",
           "[npc][unit_alarm_motion_062]" )
{
    const bool cannibal = GENERATE( false, true );
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    r062_alarm_scene scene( cannibal );
    npc &recipient = *scene.actors[1];
    recipient.set_sleepiness( 400 );
    recipient.fall_asleep( 1_hours );
    const auto before = recipient.pos_abs();
    scene.attack();
    REQUIRE_FALSE( recipient.sees( get_map(), get_avatar() ) );
    bool moved_unseen = false;
    for( int turn = 0; turn < 24; ++turn ) {
        scene.step();
        moved_unseen |= recipient.pos_abs() != before && !recipient.sees( get_map(), get_avatar() );
    }
    CAPTURE( cannibal, recipient.pos_abs(), recipient.in_sleep_state(), moved_unseen );
    CHECK_FALSE( recipient.in_sleep_state() );
    CHECK( moved_unseen );
}

TEST_CASE( "unit alarm is finite exact membership and preserves forced rest",
           "[npc][unit_alarm_limits_062]" )
{
    const bool cannibal = GENERATE( false, true );
    const std::string condition = GENERATE( std::string( "ordinary" ), std::string( "narcosis" ),
                                            std::string( "suspend" ), std::string( "exhausted" ),
                                            std::string( "deaf" ), std::string( "remote" ),
                                            std::string( "foreign" ) );
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    r062_alarm_scene scene( cannibal );
    npc &recipient = *scene.actors[1];
    recipient.set_sleepiness( condition == "exhausted" ? 1100 : 400 );
    recipient.fall_asleep( 1_hours );
    if( condition == "narcosis" || condition == "suspend" || condition == "deaf" ) {
        recipient.add_effect( efftype_id( condition == "suspend" ? "npc_suspend" : condition ), 1_hours );
    }
    if( condition == "remote" ) {
        recipient.setpos( get_map(), tripoint_bub_ms( 125, 125, 0 ) );
    }
    if( condition == "foreign" ) {
        auto &world = overmap_buffer.global_state.bandit_live_world;
        const auto member = world.sites.front().members.back();
        world.sites.front().members.pop_back();
        auto other = world.sites.front();
        other.site_id += ":unrelated";
        other.members = { member };
        world.sites.push_back( other );
    }
    const auto before = recipient.pos_abs();
    scene.attack();
    scene.step();
    CAPTURE( cannibal, condition, recipient.get_sleepiness() );
    const bool delivered = condition != "deaf" && condition != "remote" &&
                           condition != "foreign" && condition != "narcosis";
    CHECK( recipient.has_active_faction_alarm() == delivered );
    if( delivered ) {
        REQUIRE( recipient.faction_alarm );
        CHECK( recipient.faction_alarm->source_id == scene.actors[0]->getID() );
        // Received attack gives the victim's incident, not the player's position.
        CHECK( recipient.faction_alarm->incident != get_avatar().pos_abs() );
    }
    if( condition == "narcosis" || condition == "suspend" || condition == "exhausted" ) {
        CHECK( recipient.in_sleep_state() );
        CHECK( recipient.pos_abs() == before );
    }
    if( condition == "ordinary" ) {
        CHECK_FALSE( recipient.in_sleep_state() );
        const auto id = recipient.getID();
        const auto source_id = scene.actors[0]->getID();
        const auto saved_position = recipient.pos_abs();
        const auto alarm_group = recipient.faction_alarm->group;
        const auto deadline = recipient.faction_alarm->until;
        const auto saved_turn = calendar::turn;
        REQUIRE( g->save() );
        const std::string world_name = world_generator->active_world->world_name;
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );
        // Reload can populate unrelated monsters from neighboring generated
        // submaps. This controlled case measures the saved unit alarm and its
        // expiry after the player leaves, without a new ambient threat.
        clear_creatures();
        CHECK( calendar::turn == saved_turn );
        auto loaded = overmap_buffer.find_npc( id );
        REQUIRE( loaded );
        scene.actors = { overmap_buffer.find_npc( source_id ), loaded };
        REQUIRE( scene.actors[0] );
        CHECK( loaded->pos_abs() == saved_position );
        REQUIRE( loaded->faction_alarm );
        CHECK( loaded->faction_alarm->group == alarm_group );
        CHECK( loaded->faction_alarm->until == deadline );
        CHECK( loaded->has_active_faction_alarm() );
        const auto position = loaded->pos_abs();
        for( int turn = 0; turn < 24; ++turn ) {
            scene.step();
        }
        CHECK( loaded->pos_abs() != position );
        // End the perceived threat without clearing an actor's needs/effects.
        get_avatar().setpos( get_map(), tripoint_bub_ms( 100, 100, -2 ) );
        calendar::turn += 31_minutes;
        scene.step();
        CHECK_FALSE( loaded->has_active_faction_alarm() );
        CHECK_FALSE( loaded->faction_alarm );
        loaded->set_sleepiness( 400 );
        bool rested = false;
        for( int turn = 0; turn < 90 && !rested; ++turn ) {
            scene.step();
            rested = loaded->in_sleep_state();
        }
        CHECK( rested );
    }
}

TEST_CASE( "perceived patrol threat wakes off shift worker and releases finite duty",
           "[npc][patrol_threat_alarm_062]" )
{
    const bool forced = GENERATE( false, true );
    const std::string condition = "awake";
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    zone_manager::get_manager().clear();
    const auto previous_turn = calendar::turn;
    map &here = get_map();
    calendar::turn = calendar::turn_zero + 1_days + 12_hours;
    get_weather().forced_temperature = 20_C;
    override_option food( "NO_NPC_FOOD", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    g->faction_manager_ptr->create_if_needed();
    const tripoint_abs_ms post = here.get_abs( tripoint_bub_ms( 60, 60, 0 ) );
    const tripoint_abs_omt camp_omt = project_to<coords::omt>( post );
    REQUIRE_FALSE( overmap_buffer.has_camp( camp_omt ) );
    overmap_buffer.add_camp( basecamp( "R062 patrol alarm", camp_omt ) );
    on_out_of_scope restore( [previous_turn, camp_omt]() {
        clear_npcs();
        zone_manager::get_manager().clear();
        overmap_buffer.remove_camp( camp_omt.xy() );
        calendar::turn = previous_turn;
    } );
    auto camp_ptr = overmap_buffer.find_camp( camp_omt.xy() );
    REQUIRE( camp_ptr );
    basecamp &camp = **camp_ptr;
    camp.set_owner( your_fac );
    camp.set_bb_pos( post );
    mapgen_place_zone( post, post + point::east, zone_type_id( "CAMP_PATROL" ),
                       your_fac, {}, "R062 patrol post" );
    get_avatar().setpos( here, tripoint_bub_ms( 100, 100, -2 ) );
    npc &first = spawn_npc( { 45, 50 }, "test_talker" );
    npc &second = spawn_npc( { 46, 50 }, "test_talker" );
    const std::vector<npc *> workers = { &first, &second };
    for( npc *worker : workers ) {
        clear_character( *worker, true );
        // clear_character resets position; establish declared initial geometry
        // before measuring any alarm or production motion.
        worker->setpos( here, tripoint_bub_ms( worker == &first ? 45 : 46, 50, 0 ) );
        worker->set_fac( faction_your_followers );
        worker->set_attitude( NPCATT_NULL );
        worker->set_mission( NPC_MISSION_CAMP_RESIDENT );
        REQUIRE( worker->is_active() );
        worker->set_sleepiness( 400 );
        worker->myclass = npc_class_id( "NC_SCAVENGER" );
        worker->set_skill_level( skill_id( "melee" ), 6 );
        worker->set_skill_level( skill_id( "unarmed" ), 6 );
        worker->personality.bravery = 10;
        worker->personality.aggression = 10;
        item knife( itype_id( "knife_combat" ) );
        REQUIRE( worker->wield( knife ) );
        REQUIRE( worker->job.set_task_priority( activity_id( "ACT_CAMP_PATROL" ), 10 ) );
        camp.add_assignee( worker->getID() );
        REQUIRE( worker->assigned_camp == camp_omt );
        if( condition != "awake" ) {
            worker->fall_asleep( 1_hours );
        }
        if( condition == "narcosis" ) {
            worker->add_effect( efftype_id( "narcosis" ), 1_hours );
        } else if( condition == "suspend" ) {
            worker->add_effect( efftype_id( "npc_suspend" ), 1_hours );
        }
    }

    const auto *normal = camp.get_current_patrol_shift_plan();
    REQUIRE( normal );
    REQUIRE( normal->roster.size() == 1 );
    npc *spotter = normal->roster.front() == first.getID() ? &first : &second;
    npc *off_shift = spotter == &first ? &second : &first;
    REQUIRE_FALSE( camp.get_current_patrol_runtime( off_shift->getID(), calendar::turn ) );
    off_shift->fall_asleep( 1_hours );
    if( forced ) {
        off_shift->add_effect( efftype_id( "narcosis" ), 1_hours );
    }
    spotter->personality.bravery = 10;
    spotter->personality.aggression = 10;
    const auto before = off_shift->pos_abs();
    here.invalidate_map_cache( 0 );
    here.build_map_cache( 0 );
    monster &threat = spawn_test_monster( "mon_zombie", spotter->pos_bub() + point::west );
    REQUIRE( spotter->sees( here, threat ) );
    const int threat_hp = threat.get_hp();
    bool alarm = false;
    bool wake = false;
    bool motion = false;
    bool defense = false;
    for( int tick = 0; tick < 30 && !spotter->is_dead() && !off_shift->is_dead(); ++tick ) {
        calendar::turn += 1_turns;
        process_monsters_and_npcs_turn_for_test();
        std::cout << "R062_PATROL_THREAT forced=" << forced << " tick=" << tick
                  << " spotter=" << spotter->getID().get_value()
                  << " pos=" << spotter->pos_abs() << " danger=" << spotter->get_ai_danger()
                  << " target=" << ( spotter->current_target() ? spotter->current_target()->disp_name() : "none" )
                  << " zombie_hp=" << threat.get_hp() << " sleep=" << spotter->in_sleep_state()
                  << " offshift_sleep=" << off_shift->in_sleep_state() << '\n';
        alarm |= camp.is_patrol_alarm_active();
        wake |= !off_shift->in_sleep_state();
        motion |= off_shift->pos_abs() != before;
        defense |= threat.get_hp() < threat_hp;
        if( forced ) {
            CHECK( off_shift->has_effect( efftype_id( "narcosis" ) ) );
            CHECK( off_shift->in_sleep_state() );
            CHECK( off_shift->pos_abs() == before );
        }
        if( threat.is_dead() ) {
            break;
        }
    }
    CAPTURE( forced, alarm, wake, motion, defense );
    CHECK( alarm );
    CHECK( defense );
    CHECK( wake == !forced );
    CHECK( motion == !forced );
    // Declared threat removal makes expiry informative; no AI effect is cleared.
    g->clear_zombies();
    calendar::turn += 31_minutes;
    process_monsters_and_npcs_turn_for_test();
    CHECK_FALSE( camp.is_patrol_alarm_active() );
    CHECK_FALSE( camp.get_current_patrol_runtime( off_shift->getID(), calendar::turn ) );
    CHECK_FALSE( off_shift->has_camp_patrol_order() );
    if( !forced ) {
        // Real fatigue can again outrank ordinary downtime after expiry;
        // below forced-collapse threshold, no sleep effect is injected.
        off_shift->set_sleepiness( 800 );
        bool rested = false;
        for( int tick = 0; tick < 90 && !rested; ++tick ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
            rested = off_shift->in_sleep_state();
        }
        CHECK( rested );
    }
}

TEST_CASE( "current operation owns voluntary sleep without owning survival or stale actors",
           "[npc][active_operation_sleep_067]" )
{
    using namespace bandit_live_world;
    clear_map_without_vision();
    clear_avatar();
    clear_npcs();
    override_option food( "NO_NPC_FOOD", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    auto saved_world = overmap_buffer.global_state.bandit_live_world;
    on_out_of_scope restore( [saved_world = std::move( saved_world )]() mutable {
        overmap_buffer.global_state.bandit_live_world = std::move( saved_world );
        clear_npcs();
    } );
    npc &actor = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( actor, true );
    actor.set_attitude( NPCATT_NULL );
    actor.set_sleepiness( 800 );
    actor.set_hunger( 0 );
    actor.set_thirst( 0 );
    actor.set_stored_kcal( actor.get_healthy_kcal() );
    actor.set_all_parts_temp_conv( BODYTEMP_NORM );
    actor.set_all_parts_temp_cur( BODYTEMP_NORM );
    get_avatar().setpos( get_map(), tripoint_bub_ms( 120, 120, 0 ) );

    site_record site;
    site.site_id = "ordinary-sleep-duty";
    site.anchor = actor.pos_abs_omt();
    member_record member;
    member.npc_id = actor.getID();
    member.state = member_state::outbound;
    site.members = { member };
    auto &assignment = site.active_outing;
    assignment.kind = outing_kind::scout_sortie;
    assignment.activity_id = "current-scout";
    assignment.camp_id = site.site_id;
    assignment.generation = 2;
    assignment.member_ids = { actor.getID() };
    assignment.started_minutes = 0;
    assignment.last_advanced_minutes = 0;
    overmap_buffer.global_state.bandit_live_world.sites = { site };
    auto &world = overmap_buffer.global_state.bandit_live_world;
    auto &live = world.sites.front();

    SECTION( "all current scout and hostile phases share the pure decision" ) {
        for( const scout_phase phase : {
                 scout_phase::assembling, scout_phase::outbound,
                 scout_phase::searching, scout_phase::observing, scout_phase::harvesting,
                 scout_phase::burned_withdrawal, scout_phase::returning_exposed,
                 scout_phase::returning_report, scout_phase::returning_home
             } ) {
            live.active_outing.phase = phase;
            CHECK( actor.has_active_operation_duty() );
        }
        live.active_hostile_operation.reservation = live.active_outing;
        live.active_outing = {};
        live.active_hostile_operation.reservation.kind = outing_kind::hostile_operation;
        for( const hostile_operation_kind kind : {
                 hostile_operation_kind::raid,
                 hostile_operation_kind::shakedown
             } ) {
            live.active_hostile_operation.operation_kind = kind;
            for( const hostile_operation_phase phase : {
                     hostile_operation_phase::assembling,
                     hostile_operation_phase::outbound, hostile_operation_phase::rallying,
                     hostile_operation_phase::waiting_night, hostile_operation_phase::approaching,
                     hostile_operation_phase::committed_contact, hostile_operation_phase::returning_home
                 } ) {
                live.active_hostile_operation.phase = phase;
                CHECK( actor.has_active_operation_duty() );
            }
        }
    }
    SECTION( "BT legacy need committed and already-selected entries cannot start bedtime" ) {
        REQUIRE( actor.has_active_operation_duty() );
        behavior::character_oracle_t oracle( &actor );
        CHECK( oracle.can_sleep( "" ) == behavior::status_t::failure );
        actor.set_moves( 100 );
        actor.execute_action( actor.address_needs( 0 ) );
        CHECK_FALSE( actor.in_sleep_state() );
        actor.set_committed_goal_for_test( "go_to_sleep" );
        actor.activity = player_activity( activity_id( "ACT_TRY_SLEEP" ) );
        actor.add_effect( effect_lying_down, 1_hours );
        CHECK( actor.execute_need_goal( "go_to_sleep" ) == npc::need_result::impossible );
        CHECK( actor.get_committed_goal().empty() );
        CHECK_FALSE( actor.in_sleep_state() );
        CHECK_FALSE( actor.activity );
        // Select the actual legacy bedtime while unaffiliated, then deliver
        // that already-selected action after the operation takes ownership.
        const auto active = world.sites;
        world.sites.clear();
        const auto stale_bedtime = actor.address_needs( 0 );
        actor.set_moves( 100 );
        actor.execute_action( stale_bedtime );
        REQUIRE( actor.in_sleep_state() );
        actor.remove_effect( effect_lying_down );
        world.sites = active;
        actor.set_moves( 100 );
        actor.execute_action( stale_bedtime );
        CHECK_FALSE( actor.in_sleep_state() );
        CHECK( actor.get_sleepiness() == 800 );
        CHECK( actor.get_attitude() == NPCATT_NULL );
        CHECK( actor.mission == NPC_MISSION_NULL );
    }
    SECTION( "ordinary sleep wakes before effects consume its scheduler moves" ) {
        actor.fall_asleep( 1_hours );
        actor.process_turn();
        CHECK_FALSE( actor.in_sleep_state() );
        CHECK( actor.get_moves() > 0 );
        CHECK( actor.get_sleepiness() == 800 );
    }
    SECTION( "actual physiological collapse producer survives duty reconciliation" ) {
        const bool deprivation = GENERATE( false, true );
        const auto previous_turn = calendar::turn;
        on_out_of_scope restore_time( [previous_turn]() {
            calendar::turn = previous_turn;
        } );
        calendar::turn = calendar::turn_zero + 1_days;
        actor.set_sleepiness( deprivation ? 0 :
                              static_cast<int>( sleepiness_levels::MASSIVE_SLEEPINESS ) );
        if( deprivation ) {
            actor.set_sleep_deprivation( SLEEP_DEPRIVATION_MASSIVE );
        }
        actor.check_needs_extremes();
        REQUIRE( actor.in_sleep_state() );
        REQUIRE( actor.is_involuntarily_asleep() );
        const int produced_sleepiness = actor.get_sleepiness();
        std::cout << "R067_COLLAPSE_PRODUCER deprivation=" << deprivation
                  << " sleepiness=" << produced_sleepiness
                  << " duration=" << to_turns<int>( actor.get_effect_dur( effect_sleep ) ) << '\n';
        actor.reconcile_active_operation_sleep();
        CHECK( actor.in_sleep_state() );
        CHECK( actor.get_sleepiness() == produced_sleepiness );
        const auto position = actor.pos_abs();
        for( int step = 0; step < 3; ++step ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
            CHECK( actor.is_involuntarily_asleep() );
            CHECK( actor.in_sleep_state() );
            CHECK( actor.pos_abs() == position );
        }
    }
    SECTION( "forced sleep episode refresh reload wake refusal removal and replacement" ) {
        const std::string boundary = GENERATE( std::string( "refresh" ), std::string( "reload" ),
                                               std::string( "wake" ), std::string( "narcosis" ), std::string( "remove" ) );
        actor.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        actor.check_needs_extremes();
        REQUIRE( actor.is_involuntarily_asleep() );
        const auto start = actor.get_effect( effect_sleep ).get_start_time();
        if( boundary == "refresh" ) {
            actor.fall_asleep( 1_minutes );
            CHECK( actor.get_effect( effect_sleep ).get_start_time() == start );
            CHECK( actor.is_involuntarily_asleep() );
            actor.reconcile_active_operation_sleep();
            CHECK( actor.in_sleep_state() );
        } else if( boundary == "reload" ) {
            std::ostringstream bytes;
            JsonOut writer( bytes );
            actor.serialize( writer );
            npc loaded;
            loaded.deserialize( json_loader::from_string( bytes.str() ).get_object() );
            REQUIRE( loaded.has_active_operation_duty() );
            REQUIRE( loaded.is_involuntarily_asleep() );
            CHECK( loaded.get_effect( effect_sleep ).get_start_time() == start );
            loaded.reconcile_schedule_on_load();
            loaded.process_turn();
            CHECK( loaded.is_involuntarily_asleep() );
            CHECK( loaded.get_sleepiness() == 990 );
        } else {
            if( boundary == "remove" ) {
                actor.remove_effect( effect_sleep );
            } else {
                if( boundary == "narcosis" ) {
                    actor.add_effect( efftype_id( "narcosis" ), 1_hours );
                    const auto duration = actor.get_effect_dur( effect_sleep );
                    actor.wake_up();
                    CHECK( actor.is_involuntarily_asleep() );
                    CHECK( actor.get_effect_dur( effect_sleep ) == duration );
                    actor.remove_effect( efftype_id( "narcosis" ) );
                }
                actor.wake_up();
                // Native wake defers removal until outside its effect iterator.
                CHECK( actor.has_effect( effect_sleep ) );
                CHECK( actor.get_effect_dur( effect_sleep ) == 0_turns );
            }
            CHECK_FALSE( actor.is_involuntarily_asleep() );
            // Even a same-turn replacement, including deferred duration0, is ordinary.
            actor.fall_asleep( 1_hours );
            CHECK_FALSE( actor.is_involuntarily_asleep() );
            CHECK( actor.get_value( "involuntary_sleep_start_turn" ).is_empty() );
            actor.reconcile_active_operation_sleep();
            CHECK_FALSE( actor.in_sleep_state() );
        }
    }
    SECTION( "actual native microsleep expires through scheduler without protecting later bedtime" ) {
        const auto previous_turn = calendar::turn;
        on_out_of_scope restore_time( [previous_turn]() {
            calendar::turn = previous_turn;
        } );
        calendar::turn = calendar::turn_zero + 1_days + 1_turns;
        actor.set_sleepiness( 800 );
        int attempts = 0;
        // Bound setup waits only until this real probabilistic producer fires;
        // no forced flag/duration or physiological stat is fabricated afterward.
        while( !actor.in_sleep_state() && attempts++ < 500 ) {
            actor.check_needs_extremes();
        }
        REQUIRE( actor.is_involuntarily_asleep() );
        REQUIRE( actor.get_effect_dur( effect_sleep ) == 30_seconds );
        std::cout << "R067_MICROSLEEP attempts=" << attempts << '\n';
        const auto position = actor.pos_abs();
        for( int step = 0; step < 32; ++step ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
            if( actor.is_involuntarily_asleep() ) {
                CHECK( actor.pos_abs() == position );
            }
        }
        CHECK_FALSE( actor.has_effect( effect_sleep ) );
        CHECK_FALSE( actor.is_involuntarily_asleep() );
        actor.fall_asleep( 1_hours );
        CHECK_FALSE( actor.is_involuntarily_asleep() );
        actor.reconcile_active_operation_sleep();
        CHECK_FALSE( actor.in_sleep_state() );
    }
    SECTION( "NPC reachable effect blackouts preserve the actual sleep after source recovery" ) {
        const std::string producer = GENERATE( std::string( "SLEEP" ),
                                               std::string( "blood_loss" ), std::string( "seizure" ) );
        const auto previous_turn = calendar::turn;
        const auto previous_rng = rng_get_engine();
        on_out_of_scope restore_clock_rng( [previous_turn, previous_rng]() {
            calendar::turn = previous_turn;
            rng_get_engine() = previous_rng;
        } );
        calendar::turn = calendar::turn_zero + 1_days + 1_turns;
        actor.set_sleepiness( 400 );
        efftype_id source;
        if( producer == "SLEEP" ) {
            load_effect_type( json_loader::from_string(
                                  R"({"id":"r067_sleep_producer","name":["blackout"],"desc":["Pass out."],"base_mods":{"sleep_amount":[120]}})" ).get_object(),
                              "test" );
            source = efftype_id( "r067_sleep_producer" );
            // Native new-effect delivery invokes actual process_one_effect.
            actor.add_effect( source, 1_turns );
        } else if( producer == "blood_loss" ) {
            source = efftype_id( "hypovolemia" );
            actor.vitamin_set( vitamin_id( "blood" ), -6000 );
            actor.add_effect( source, 1_turns, bodypart_str_id::NULL_ID(), false, 4, true, true );
            // Seeds select the real probabilistic branch using the existing
            // minstd_rand0/uniform distributions, not a replacement RNG.
            rng_get_engine().seed( 917 );
            actor.process_effects();
        } else {
            source = efftype_id( "toxin_buildup" );
            actor.add_effect( source, 1_turns, bodypart_str_id::NULL_ID(), false, 3, true, true );
            rng_get_engine().seed( 698276 );
            actor.process_effects();
        }
        REQUIRE( actor.has_effect( effect_sleep ) );
        REQUIRE_FALSE( actor.is_dead() );
        const auto duration = actor.get_effect_dur( effect_sleep );
        if( producer == "SLEEP" ) {
            CHECK( duration == 120_seconds );
        } else if( producer == "blood_loss" ) {
            CHECK( duration >= 119_seconds );
            CHECK( duration <= 5_minutes );
        } else {
            REQUIRE( actor.has_effect( efftype_id( "stunned" ) ) );
            CHECK( duration >= 29_seconds );
            CHECK( duration <= 4_minutes );
            // Existing secondary effects can be independently removed. Their
            // presence is not a lifetime-bound cause of this actual sleep.
            actor.remove_effect( efftype_id( "stunned" ) );
            actor.remove_effect( efftype_id( "downed" ) );
            actor.remove_effect( efftype_id( "motor_seizure" ) );
        }
        if( producer == "blood_loss" ) {
            // Declared recovery through the existing vitamin API prevents
            // ongoing deficiency from recreating the initiating effect. This
            // is not proof of native treatment; the sleep itself was native.
            actor.vitamin_set( vitamin_id( "blood" ), 0 );
        }
        CHECK_FALSE( actor.duty_incapacitated() );
        actor.reconcile_active_operation_sleep();
        CHECK( actor.in_sleep_state() );
        CHECK( actor.is_involuntarily_asleep() );
        const auto position = actor.pos_abs();
        for( int step = 0; step < 3; ++step ) {
            calendar::turn += 1_turns;
            process_monsters_and_npcs_turn_for_test();
        }
        // The initiating effect naturally expires; the actual longer sleep
        // must remain protected without relying on that effect's presence.
        CHECK_FALSE( actor.has_effect( source ) );
        CHECK( actor.in_sleep_state() );
        CHECK( actor.is_involuntarily_asleep() );
        CHECK( actor.pos_abs() == position );
        CHECK( actor.get_sleepiness() < sleepiness_levels::MASSIVE_SLEEPINESS );
        std::cout << "R067_EFFECT_BLACKOUT producer=" << producer
                  << " duration=" << to_turns<int>( duration )
                  << " sleepiness=" << actor.get_sleepiness() << '\n';
    }
    SECTION( "teleglow NPC early return excludes its avatar-only blackout" ) {
        actor.add_effect( efftype_id( "teleglow" ), 2_days, bodypart_str_id::NULL_ID(), false, 1, true,
                          true );
        const auto before_rng = rng_get_engine();
        const auto position = actor.pos_abs();
        actor.hardcoded_effects( actor.get_effect( efftype_id( "teleglow" ) ) );
        CHECK( rng_get_engine() == before_rng );
        CHECK_FALSE( actor.in_sleep_state() );
        CHECK_FALSE( actor.is_involuntarily_asleep() );
        CHECK( actor.pos_abs() == position );
    }
    SECTION( "current and stale persisted actor leases keep their identity across reload" ) {
        const bool stale = GENERATE( false, true );
        bandit_live_world_projection_lease lease;
        lease.present = true;
        lease.site_id = live.site_id;
        lease.activity_id = live.active_outing.activity_id;
        lease.owner = "abstract";
        lease.generation = stale ? 1 : 2;
        lease.handoff_epoch = 0;
        lease.last_advanced_minutes = 0;
        actor.set_bandit_live_world_projection_lease( lease );
        actor.fall_asleep( 1_hours );
        std::ostringstream bytes;
        JsonOut writer( bytes );
        actor.serialize( writer );
        npc loaded;
        loaded.deserialize( json_loader::from_string( bytes.str() ).get_object() );
        REQUIRE( loaded.in_sleep_state() );
        CHECK( loaded.has_active_operation_duty() == !stale );
        loaded.reconcile_schedule_on_load();
        CHECK( loaded.in_sleep_state() == stale );
        CHECK( loaded.get_sleepiness() == 800 );
        CHECK( loaded.get_bandit_live_world_projection_lease().generation == lease.generation );
    }
    SECTION( "forced collapse and flight remain distinct" ) {
        const std::string condition = GENERATE( std::string( "narcosis" ),
                                                std::string( "npc_suspend" ), std::string( "stunned" ),
                                                std::string( "downed" ), std::string( "collapse" ), std::string( "flight" ),
                                                std::string( "cannot_move" ) );
        actor.fall_asleep( 1_hours );
        if( condition == "collapse" ) {
            actor.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        } else if( condition == "cannot_move" ) {
            load_effect_type( json_loader::from_string(
                                  R"({"id":"r067_forced_incapacity","name":["incapacitated"],"desc":["Cannot move."],"flags":["CANNOT_MOVE"]})" ).get_object(),
                              "test" );
            actor.add_effect( efftype_id( "r067_forced_incapacity" ), 1_hours );
        } else if( condition == "flight" ) {
            actor.set_attitude( NPCATT_FLEE_TEMP );
            actor.add_effect( efftype_id( "npc_run_away" ), 1_hours );
        } else {
            actor.add_effect( efftype_id( condition ), 1_hours );
        }
        actor.reconcile_schedule_on_load();
        actor.reconcile_active_operation_sleep();
        if( condition == "flight" ) {
            CHECK_FALSE( actor.in_sleep_state() );
            CHECK( actor.get_attitude() == NPCATT_FLEE_TEMP );
            CHECK( actor.has_effect( efftype_id( "npc_run_away" ) ) );
        } else {
            CHECK( actor.in_sleep_state() );
            CHECK( actor.duty_incapacitated() );
            CHECK( actor.get_sleepiness() == ( condition == "collapse" ?
                                               static_cast<int>( sleepiness_levels::MASSIVE_SLEEPINESS ) : 800 ) );
        }
    }
    SECTION( "released dead stale foreign and ambiguous ownership grant no duty" ) {
        const std::string condition = GENERATE( std::string( "home" ), std::string( "dead" ),
                                                std::string( "resolved" ), std::string( "casualty" ), std::string( "applied" ),
                                                std::string( "lost" ), std::string( "foreign" ), std::string( "stale_lease" ),
                                                std::string( "two_sites" ), std::string( "cursor_only" ), std::string( "cleared" ) );
        if( condition == "home" ) {
            live.members.front().state = member_state::at_home;
        }
        if( condition == "dead" ) {
            live.members.front().state = member_state::dead;
        }
        if( condition == "resolved" ) {
            live.active_outing.resolved_member_ids = { actor.getID() };
        }
        if( condition == "casualty" ) {
            live.active_outing.casualty_ids = { actor.getID() };
        }
        if( condition == "applied" ) {
            live.applied_return_generation = 2;
        }
        if( condition == "lost" ) {
            live.active_outing.phase = scout_phase::lost;
        }
        if( condition == "foreign" ) {
            live.active_outing.camp_id = "other-camp";
        }
        if( condition == "stale_lease" ) {
            bandit_live_world_projection_lease lease;
            lease.present = true;
            lease.site_id = live.site_id;
            lease.activity_id = live.active_outing.activity_id;
            lease.generation = 1;
            lease.owner = "abstract";
            lease.handoff_epoch = 0;
            actor.set_bandit_live_world_projection_lease( lease );
        }
        if( condition == "two_sites" ) {
            world.sites.push_back( live );
        }
        if( condition == "cursor_only" ) {
            live.active_outing.member_ids.clear();
        }
        if( condition == "cleared" ) {
            live.active_outing = {};
        }
        actor.fall_asleep( 1_hours );
        REQUIRE_FALSE( actor.has_active_operation_duty() );
        actor.reconcile_active_operation_sleep();
        CHECK( actor.in_sleep_state() );
        // The ordinary needs decision becomes available again on real release.
        behavior::character_oracle_t oracle( &actor );
        CHECK( oracle.can_sleep( "" ) == behavior::status_t::running );
    }
}

TEST_CASE( "loaded NPC outside avatar sound cutoff still hears a local robbery demand",
           "[npc][audible_demand_cutoff_067]" )
{
    const bool loaded = GENERATE( true, false );
    INFO( loaded );
    clear_map();
    clear_avatar();
    on_out_of_scope cleanup( []() {
        sounds::reset_sounds();
        clear_npcs();
    } );
    get_avatar().setpos( get_map(), tripoint_bub_ms( 100, 100, 0 ) );
    npc &speaker = spawn_npc( point_bub_ms( 20, 20 ), "test_talker" );
    npc &hearer = spawn_npc( point_bub_ms( 21, 20 ), "test_talker" );
    REQUIRE( rl_dist( hearer.pos_bub(), get_avatar().pos_bub() ) >= MAX_VIEW_DISTANCE );
    REQUIRE( get_map().inbounds( hearer.pos_bub() ) );
    REQUIRE( hearer.can_hear( speaker.pos_bub(), speaker.get_shout_volume() ) );
    hearer.set_mutation( trait_id( "HEAVYSLEEPER2" ) );
    hearer.fall_asleep( 1_hours );
    hearer.set_moves( 19 );
    sounds::reset_sounds();
    REQUIRE( speaker.shout( "ordinary speech" ) > 2 );
    sounds::process_sound_markers( &hearer, true );
    CHECK( hearer.get_effect_dur( efftype_id( "sleep" ) ) == 1_hours );
    sounds::reset_sounds();
    // A real native voice event: an unknown operation cannot gain a receiver,
    // while native audibility still wakes an ordinary sleeping bystander.
    const sounds::robbery_demand demand{ "unknown-site", "unknown-operation", 1,
                                         speaker.getID(), to_turn<int>( calendar::turn ) };
    REQUIRE( speaker.shout( "We want payment. Pay us, or fight!", false, &demand ) > 2 );
    if( !loaded ) {
        g->remove_npc( hearer.getID() );
    }
    sounds::process_sound_markers( &hearer, true );
    std::cout << "R067_DEMAND_CUTOFF loaded=" << loaded
              << " speaker=" << speaker.pos_abs() << " volume=" << speaker.get_shout_volume()
              << " recipient=" << hearer.pos_abs() << " avatar=" << get_avatar().pos_abs()
              << " avatar_distance=" << rl_dist( hearer.pos_bub(), get_avatar().pos_bub() )
              << " ordinary_cutoff=" << MAX_VIEW_DISTANCE << '\n';
    CHECK( hearer.get_effect_dur( efftype_id( "sleep" ) ) == ( loaded ? 0_turns : 1_hours ) );
    CHECK( hearer.get_moves() == 19 );
    CHECK( hearer.in_sleep_state() );
    hearer.Creature::process_effects();
    CHECK( hearer.in_sleep_state() == !loaded );
}


TEST_CASE( "NPC pulp interrupts a real sorting route and resumes its pending job",
           "[npc][pulp_job_continuation_067]" )
{
    const std::string mode = GENERATE( "ordinary", "backlog", "corpse_gone", "blocked",
                                       "fire", "reload", "nonpulp", "flee", "flee_reload", "flee_expired_reload", "guard_order", "reassigned", "reassigned_reload" );
    const bool reassigned = mode == "reassigned" || mode == "reassigned_reload";
    CAPTURE( mode );
    override_option food( "NO_NPC_FOOD", "true" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    restore_on_out_of_scope restore_clock( calendar::turn );
    restore_on_out_of_scope restore_debug( debug_mode );
    debug_mode = false; // Enabled diagnostics are exercised by the separate control.
    clear_avatar();
    clear_map();
    clear_npcs();
    zone_manager &zones = zone_manager::get_manager();
    zones.clear();
    on_out_of_scope cleanup( [&]() {
        clear_npcs();
        zones.clear();
    } );
    set_time_to_day();
    map &here = get_map();
    get_avatar().setpos( here, tripoint_bub_ms( 60, 60, 0 ), false );
    npc *worker = &spawn_npc( { 61, 60 }, "thug" );
    clear_character( *worker );
    worker->setpos( here, tripoint_bub_ms( 61, 60, 0 ), false );
    worker->set_fac( faction_your_followers );
    worker->rules.set_flag( ally_rule::allow_pulp );
    worker->rules.engagement = combat_engagement::FREE_FIRE;
    worker->worn.wear_item( *worker, item( itype_backpack ), false, false );
    const auto corpse_pos = worker->pos_bub();
    const auto source = corpse_pos + point( 4, 0 );
    const auto target = corpse_pos + point( 8, 0 );
    for( const auto &pos : {
             source, target
         } ) {
        here.ter_set( pos, ter_id( "t_floor" ) );
    }
    zones.add( "Pulp test source", zone_type_id( "LOOT_UNSORTED" ), faction_your_followers,
               false, true, here.get_abs( source ), here.get_abs( source ) );
    zones.add( "Pulp test destination", zone_type_id( "LOOT_FOOD" ), faction_your_followers,
               false, true, here.get_abs( target ), here.get_abs( target ) );
    item delivery( itype_id( "test_apple" ) );
    delivery.set_var( "pulp_continuation_067", std::string( "one" ) );
    REQUIRE( delivery.get_var( "pulp_continuation_067" ) == "one" );
    delivery.set_owner( *worker );
    here.add_item_or_charges( source, delivery );
    const int64_t source_uid = here.i_at( source ).begin()->uid().get_value();
    here.build_map_cache( 0 );
    REQUIRE( zones.get_near_zone_type_for_item( delivery, worker->pos_abs(), MAX_VIEW_DISTANCE,
             worker->get_faction_id() ) == zone_type_id( "LOOT_FOOD" ) );
    worker->assign_activity( zone_sort_activity_actor() );
    // The actual sorting actor discovers the source and uses the ordinary
    // route producer, before a corpse or pulp activity exists.
    for( int decision = 0; decision < 8 && !worker->has_destination(); ++decision ) {
        worker->set_moves( 100 );
        worker->do_player_activity();
    }
    REQUIRE( worker->has_destination() );
    REQUIRE_FALSE( worker->activity );
    REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
    const auto job_mission = worker->mission;
    const auto job_attitude = worker->get_attitude();
    player_activity backlog( activity_id( "ACT_WAIT" ), 100 );
    backlog.auto_resume = true;
    backlog.str_values = { "pending-parent-067" };
    worker->backlog.push_back( backlog );
    if( mode != "nonpulp" ) {
        here.add_item_or_charges( corpse_pos, item::make_corpse( mtype_id( "mon_zombie" ) ) );
        here.process_items();
        for( int decision = 0; decision < 5 &&
             worker->activity.id() != activity_id( "ACT_PULP" ); ++decision ) {
            worker->set_moves( 100 );
            worker->move();
        }
        REQUIRE( worker->activity.id() == activity_id( "ACT_PULP" ) );
        REQUIRE( worker->has_destination() );
        const int damage_before = here.i_at( corpse_pos ).begin()->damage();
        worker->set_moves( 100 );
        worker->move();
        CHECK( worker->get_moves() < 100 );
        CHECK( here.i_at( corpse_pos ).begin()->damage() > damage_before );
        CHECK( worker->mission == job_mission );
        CHECK( worker->get_attitude() == job_attitude );
        REQUIRE( worker->backlog.size() == 1 );
        CHECK( worker->backlog.front().auto_resume );
        CHECK( worker->backlog.front().str_values == backlog.str_values );
        REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
        worker->set_moves( mode == "backlog" ? 6000 : 100 );
        const std::string guard_error = capture_debugmsg_during( [&]() {
            process_monsters_and_npcs_turn_for_test();
        } );
        CHECK( guard_error.empty() );
        CHECK_FALSE( worker->has_effect( effect_npc_suspend ) );
    }
    if( reassigned ) {
        REQUIRE( worker->activity.id() == activity_id( "ACT_PULP" ) );
        talk_function::sort_loot( *worker );
        REQUIRE( worker->activity.id() == ACT_MOVE_LOOT );
        REQUIRE_FALSE( worker->has_destination() );
        REQUIRE( worker->peek_destination_activity().is_null() );
        REQUIRE( worker->backlog.size() == 2 );
        CHECK( worker->backlog.front().id() == activity_id( "ACT_PULP" ) );
        CHECK( worker->backlog.back().str_values == backlog.str_values );
    }
    if( mode == "corpse_gone" ) {
        here.i_clear( corpse_pos );
    }
    if( mode == "blocked" ) {
        for( int dx = -1; dx <= 1; ++dx ) {
            for( int dy = -1; dy <= 1; ++dy ) {
                here.ter_set( source + point( dx, dy ), ter_id( "t_rock" ) );
            }
        }
        here.invalidate_map_cache( 0 );
        here.build_map_cache( 0 );
        CHECK( here.route( *worker, pathfinding_target::adjacent( source ) ).empty() );
        worker->set_moves( 100 );
        worker->move();
        REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
        REQUIRE_FALSE( worker->has_effect( effect_npc_suspend ) );
        // Open the same terrain route: do not reassign the job, destination,
        // activity or worker position to manufacture its recovery.
        for( int dx = -1; dx <= 1; ++dx ) {
            for( int dy = -1; dy <= 1; ++dy ) {
                here.ter_set( source + point( dx, dy ), ter_id( "t_floor" ) );
            }
        }
        here.invalidate_map_cache( 0 );
        here.build_map_cache( 0 );
        REQUIRE_FALSE( here.route( *worker, pathfinding_target::adjacent( source ) ).empty() );
    }
    if( mode == "fire" ) {
        here.add_field( corpse_pos, field_type_id( "fd_fire" ), 3 );
        const auto before = worker->pos_abs();
        bool displaced = false;
        for( int step = 0; step < 12 && !displaced; ++step ) {
            worker->set_moves( 100 );
            worker->move();
            displaced = worker->pos_abs() != before;
        }
        REQUIRE( displaced ); // Actual danger action, not a manually moved NPC.
        here.remove_field( corpse_pos, field_type_id( "fd_fire" ) );
        // Corpse removal makes safe recovery deterministic without restoring
        // obsolete coordinates or fabricating a route/activity transition.
        here.i_clear( corpse_pos );
        worker->set_moves( 100 );
        worker->move();
        CHECK( worker->activity.id() != activity_id( "ACT_PULP" ) );
        REQUIRE( worker->backlog.size() == 1 );
        CHECK( worker->backlog.front().auto_resume );
        CHECK( worker->backlog.front().str_values == backlog.str_values );
    }
    const bool fleeing = mode == "flee" || mode == "flee_reload" ||
                         mode == "flee_expired_reload" || mode == "guard_order";
    if( fleeing ) {
        // Give the native fleeing selector a genuine reachable retreat
        // destination rather than assuming fear alone forces displacement.
        const auto retreat = here.get_abs( corpse_pos + point( 4, 4 ) );
        zones.add( "Pulp safe retreat", zone_type_id( "NPC_RETREAT" ), faction_your_followers,
                   false, true, retreat, retreat );
        REQUIRE( zones.get_nearest( zone_type_id( "NPC_RETREAT" ), worker->pos_abs(),
                                    MAX_VIEW_DISTANCE, worker->get_faction_id() ) == retreat );
        worker->set_attitude( NPCATT_FLEE_TEMP );
        REQUIRE( worker->has_effect( efftype_id( "npc_flee_player" ) ) );
        worker->get_effect( efftype_id( "npc_flee_player" ) ).set_duration( 6_turns );
        // A fire is an actual grounded interruption; temporary fear on an
        // otherwise safe allied worker is not itself proof of flight motion.
        here.add_field( corpse_pos, field_type_id( "fd_fire" ), 3 );
        const int corpse_damage_during_danger = here.i_at( corpse_pos ).begin()->damage();
        const auto origin = worker->pos_abs();
        for( int step = 0; step < 3; ++step ) {
            calendar::turn += 1_turns;
            worker->process_turn();
            REQUIRE( worker->has_effect( efftype_id( "npc_flee_player" ) ) );
            worker->set_moves( 100 );
            worker->move();
            CHECK( worker->get_attitude() == NPCATT_FLEE_TEMP );
            CHECK( worker->activity.id() != ACT_MOVE_LOOT );
            CHECK( here.i_at( corpse_pos ).begin()->damage() == corpse_damage_during_danger );
            std::cout << "pulp_survival mode=" << mode << " step=" << step
                      << " position=" << worker->pos_abs().to_string()
                      << " flee_effect=" << worker->has_effect( efftype_id( "npc_flee_player" ) )
                      << " fire_escape=" << worker->has_effect( efftype_id( "npc_fire_bad" ) )
                      << " alive=" << !worker->is_dead_state()
                      << " dangerous_field=" << worker->sees_dangerous_field( worker->pos_bub() )
                      << " current=" << worker->activity.id().str()
                      << " route_steps=" << worker->path.size() << '\n';
            REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
            REQUIRE( worker->backlog.size() == 1 );
            CHECK( worker->backlog.front().auto_resume );
            CHECK( worker->backlog.front().str_values == backlog.str_values );
            CHECK( here.i_at( source ).size() == 1 );
            CHECK( here.i_at( target ).empty() );
        }
        REQUIRE( worker->pos_abs() != origin ); // Native hazard escape, not displacement injection.
        // Equally safe adjacent tiles are chosen randomly; three native moves
        // do not promise a particular distance from the original fire.  Check
        // survival and actual field safety before removing the hazard instead.
        REQUIRE_FALSE( worker->is_dead_state() );
        REQUIRE_FALSE( worker->sees_dangerous_field( worker->pos_bub() ) );
        here.remove_field( corpse_pos, field_type_id( "fd_fire" ) );
        worker->set_moves( 100 );
        worker->move();
        CHECK( worker->activity.id() != activity_id( "ACT_PULP" ) );
        CHECK( worker->get_attitude() == NPCATT_FLEE_TEMP );
    }
    if( mode == "reload" || mode == "flee_reload" || mode == "flee_expired_reload" ||
        mode == "reassigned_reload" ) {
        const auto id = worker->getID();
        const auto position = worker->pos_abs();
        REQUIRE( world_generator->active_world );
        const auto world_name = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world_name ) );
        clear_creatures(); // Unrelated generated wildlife is outside this job control.
        auto loaded = overmap_buffer.find_npc( id );
        REQUIRE( loaded );
        worker = loaded.get();
        REQUIRE( worker->is_active() );
        CHECK( worker->pos_abs() == position );
        if( fleeing ) {
            CHECK( worker->get_attitude() == NPCATT_FLEE_TEMP );
            REQUIRE( worker->has_effect( efftype_id( "npc_flee_player" ) ) );
            CHECK( worker->activity.id() != activity_id( "ACT_PULP" ) );
        } else {
            REQUIRE( worker->activity.id() == ( reassigned ? ACT_MOVE_LOOT : activity_id( "ACT_PULP" ) ) );
        }
        if( reassigned ) {
            REQUIRE_FALSE( worker->has_destination() );
            REQUIRE( worker->peek_destination_activity().is_null() );
            REQUIRE( worker->backlog.size() == 2 );
            CHECK( worker->backlog.front().id() == activity_id( "ACT_PULP" ) );
            CHECK( worker->backlog.back().str_values == backlog.str_values );
        } else {
            REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
            REQUIRE( worker->backlog.size() == 1 );
            CHECK( worker->backlog.front().auto_resume );
            CHECK( worker->backlog.front().str_values == backlog.str_values );
        }
        CHECK( worker->mission == job_mission );
        CHECK( worker->get_attitude() == ( fleeing ? NPCATT_FLEE_TEMP : job_attitude ) );
    }
    if( fleeing ) {
        if( mode == "flee_expired_reload" ) {
            worker->on_unload();
            calendar::turn += 8_turns;
            worker->on_load( &here ); // Actual body catch-up expiry after registered reload.
            CHECK( worker->get_attitude() == job_attitude );
        }
        for( int tick = 0; tick < 8 && worker->has_effect( efftype_id( "npc_flee_player" ) ); ++tick ) {
            calendar::turn += 1_turns;
            worker->process_turn(); // Native effect expiry, no remove_effect shortcut.
        }
        REQUIRE_FALSE( worker->has_effect( efftype_id( "npc_flee_player" ) ) );
        if( mode == "guard_order" ) {
            REQUIRE_FALSE( worker->has_player_activity() );
            REQUIRE( worker->peek_destination_activity().id() == ACT_MOVE_LOOT );
            talk_function::assign_guard( *worker );
            CHECK( worker->get_attitude() == NPCATT_NULL );
            CHECK( worker->mission == NPC_MISSION_GUARD_ALLY );
            CHECK( here.i_at( target ).empty() );
            return;
        }
        worker->set_moves( 100 );
        worker->move(); // Actual move expiry caller must restore the pending job's owner.
        CHECK( worker->get_attitude() == job_attitude );
        CHECK( worker->mission == job_mission );
        REQUIRE( worker->backlog.size() == 1 );
        CHECK( worker->backlog.front().auto_resume );
    }
    std::optional<int64_t> delivered_uid;
    const auto delivered_count = [&]() {
        int count = 0;
        for( const item &it : here.i_at( target ) ) {
            if( it.get_var( "pulp_continuation_067" ) == "one" ) {
                // The native sorter copies into the destination and removes
                // the source. item_uid copy construction creates a new UID;
                // track that actual delivered root, then require it stable.
                const int64_t current_uid = it.uid().get_value();
                CHECK( current_uid > 0 );
                CHECK( current_uid != source_uid );
                if( !delivered_uid ) {
                    delivered_uid = current_uid;
                }
                CHECK( current_uid == *delivered_uid );
                CHECK( it.typeId() == itype_id( "test_apple" ) );
                ++count;
            }
        }
        return count;
    };
    const int work_bound = g->calculate_pulpability( *worker,
                           mtype_id( "mon_zombie" ).obj() ).time_to_pulp + 128;
    for( int turn = 0; turn < work_bound && delivered_count() == 0; ++turn ) {
        calendar::turn += 1_turns;
        worker->process_turn(); // Age native fire/panic effects before the next action pass.
        worker->set_moves( mode == "backlog" ? 6000 : 100 );
        worker->move();
        REQUIRE_FALSE( worker->has_effect( effect_npc_suspend ) );
    }
    {
        CAPTURE( worker->activity.id().str(), worker->peek_destination_activity().id().str(),
                 worker->has_destination(), worker->pos_abs(), worker->get_moves(), work_bound );
        std::cout << "pulp_endpoint mode=" << mode << " act=" << worker->activity.id().str()
                  << " pending=" << worker->peek_destination_activity().id().str()
                  << " position=" << worker->pos_abs().to_string() << " work_bound=" << work_bound
                  << " delivery=" << delivered_count() << " source_roots=" << here.i_at( source ).size()
                  << " target_roots=" << here.i_at( target ).size()
                  << " fire_effect=" << to_turns<int>( worker->get_effect_dur( efftype_id( "npc_fire_bad" ) ) )
                  << " fear_effect=" << to_turns<int>( worker->get_effect_dur( efftype_id( "npc_flee_player" ) ) )
                  << " runaway_effect=" << to_turns<int>( worker->get_effect_dur( effect_npc_run_away ) ) << '\n';
        // A 6000-move pass may execute and finish the destination job before
        // this snapshot. Actual tagged delivery, not sampling its activity ID,
        // proves the real retained actor resumed and completed the job.
        REQUIRE( delivered_count() == 1 );
        for( int turn = 0; turn < 8; ++turn ) {
            calendar::turn += 1_turns;
            worker->process_turn();
            worker->set_moves( 100 );
            worker->move();
        }
        CHECK( delivered_count() == 1 );
        for( const item &it : here.i_at( source ) ) {
            CHECK( it.get_var( "pulp_continuation_067" ) != "one" );
        }
    }
}


TEST_CASE( "pulp ability diagnostics format numeric native values without errors",
           "[npc][pulp_debug_format_067]" )
{
    clear_avatar();
    restore_on_out_of_scope restore_debug( debug_mode );
    restore_on_out_of_scope restore_filters( debugmode::enabled_filters );
    debug_mode = true;
    debugmode::enabled_filters = { debugmode::DF_ACTIVITY };
    const std::string errors = capture_debugmsg_during( [&]() {
        const auto ability = g->calculate_character_ability_to_pulp( get_avatar() );
        CHECK( ability.nominal_pulp_power > 0 );
    } );
    CHECK( errors.empty() );
}

TEST_CASE( "npc_trade_test", "[npc][trade]" )
{
    // note for readers of this test: transfer_items() can't be called multiple times
    // with escrow. it removes items from the player.
    clear_avatar();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    avatar &you = get_avatar();
    you.clear_worn();

    std::list<item_location *> from_map;
    std::vector<std::pair<item_location, int>> try_trade;

    try_trade.emplace_back( you.i_add( item( itype_backpack ) ), 1 );
    REQUIRE( you.has_weapon() );

    std::list<item> escrow;
    const item_filter has_filthy = []( const item & it ) {
        return it.is_filthy();
    };

    SECTION( "npc wants to trade a backpack.  (control)" ) {
        escrow = npc_trading::transfer_items( try_trade, you, guy, from_map, true );
        REQUIRE( escrow.size() == 1 );
        REQUIRE( !you.has_weapon() );
    }

    SECTION( "npc wants to trade a backpack containing a backpack" ) {
        clear_avatar();
        you.clear_worn();
        try_trade.clear();
        try_trade.emplace_back( you.i_add( item( itype_backpack ) ), 1 );
        item_location inner_backpack = you.i_add( item( itype_backpack ) );
        REQUIRE( you.get_wielded_item() == try_trade.front().first );

        escrow = npc_trading::transfer_items( try_trade, you, guy, from_map, true );
        REQUIRE( escrow.size() == 1 );
        REQUIRE( !escrow.front().empty_container() );
        REQUIRE( !you.has_weapon() );
    }

    SECTION( "npc refuses the filthy item in the trade" ) {
        clear_avatar();
        you.clear_worn();
        try_trade.clear();
        try_trade.emplace_back( you.i_add( item( itype_backpack ) ), 1 );
        item filthy_backpack( itype_backpack );
        filthy_backpack.set_flag( json_flag_FILTHY );
        you.i_add( filthy_backpack );
        REQUIRE( you.has_item_with( has_filthy ) );

        escrow = npc_trading::transfer_items( try_trade, you, guy, from_map, true );
        REQUIRE( escrow.size() == 1 );
        REQUIRE( escrow.front().empty_container() );
        // dropped the unwanted item
        REQUIRE( map_cursor( you.pos_abs() ).has_item_with( has_filthy ) );
    }
}

TEST_CASE( "follower_speech_reaches_the_player", "[npc][sound]" )
{
    clear_map_without_vision();
    clear_avatar();
    // rainstorm's sound_attn must be covered by the speech volume
    const weather_type_id sky = GENERATE( weather_clear, weather_rainstorm );
    CAPTURE( sky.str() );
    scoped_weather_override weather( sky );
    map &here = get_map();
    Character &player = get_player_character();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    REQUIRE( guy.is_player_ally() );
    const int distance = GENERATE( 1, 3, 6 );
    CAPTURE( distance );
    player.setpos( here, guy.pos_bub() + tripoint( distance, 0, 0 ) );
    REQUIRE( rl_dist( guy.pos_bub(), player.pos_bub() ) == distance );

    sounds::reset_sounds();
    Messages::clear_messages();
    guy.say( "Can we stop for water?" );
    sounds::process_sound_markers( &player );

    const std::vector<std::pair<std::string, std::string>> log = Messages::recent_messages( 0 );
    CHECK( std::any_of( log.begin(), log.end(), []( const std::pair<std::string, std::string> &m ) {
        return m.second.find( "Can we stop for water?" ) != std::string::npos;
    } ) );
}

TEST_CASE( "npc_tiredness_reading_matches_the_threshold", "[npc][talk]" )
{
    clear_map_without_vision();
    clear_avatar();
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    REQUIRE( guy.is_player_ally() );
    const int tired = static_cast<int>( sleepiness_levels::TIRED );
    const auto reading_at = [&guy]( const int sleepiness ) {
        guy.set_sleepiness( sleepiness );
        return get_const_talker_for( guy )->evaluation_by( *get_const_talker_for( get_avatar() ) );
    };

    SECTION( "just below tired: a countdown that hasn't run out" ) {
        const std::string info = reading_at( tired - 1 );
        CAPTURE( info );
        CHECK( info.find( "Not tired" ) != std::string::npos );
        CHECK( info.find( "Will need to sleep in" ) != std::string::npos );
        CHECK( info.find( "0 seconds" ) == std::string::npos );
    }
    SECTION( "at tired: no countdown" ) {
        const std::string info = reading_at( tired );
        CAPTURE( info );
        CHECK( info.find( "Tired" ) != std::string::npos );
        CHECK( info.find( "Not tired" ) == std::string::npos );
        CHECK( info.find( "Will need to sleep in" ) == std::string::npos );
    }
    SECTION( "dead tired and exhausted also start at their level" ) {
        const int dead_tired = static_cast<int>( sleepiness_levels::DEAD_TIRED );
        const int exhausted = static_cast<int>( sleepiness_levels::EXHAUSTED );
        CHECK( reading_at( dead_tired - 1 ).find( "Dead tired" ) == std::string::npos );
        CHECK( reading_at( dead_tired ).find( "Dead tired" ) != std::string::npos );
        CHECK( reading_at( exhausted - 1 ).find( "Exhausted" ) == std::string::npos );
        CHECK( reading_at( exhausted ).find( "Exhausted" ) != std::string::npos );
    }
}

TEST_CASE( "follower_closing_a_door_stays_a_follower", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    npc &guy = spawn_npc( { 52, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 52, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.set_attitude( NPCATT_FOLLOW );
    guy.set_mission( NPC_MISSION_NULL );
    guy.rules.set_flag( ally_rule::close_doors );
    const tripoint_bub_ms door = guy.pos_bub() + tripoint::east;
    // shopkeeper class restocks on spawn, stock can land in the doorway
    here.i_clear( door );
    here.ter_set( door, ter_t_door_o );
    here.ter_set( door + tripoint( 3, 0, 0 ), ter_t_water_sh );
    here.build_map_cache( 0 );

    // step through the doorway: closing it behind itself is an assigned activity
    guy.set_moves( 100 );
    guy.move_to( door );
    guy.set_moves( 100 );
    guy.move_to( door + tripoint::east );
    REQUIRE( guy.activity );
    REQUIRE( guy.get_attitude() == NPCATT_ACTIVITY );

    WHEN( "thirsty, water in sight next turn" ) {
        guy.set_thirst( 600 );
        run_npc_turn( guy );
        THEN( "it closed the door and follows again" ) {
            CHECK( here.ter( door ) == ter_t_door_c );
            CHECK( guy.get_attitude() == NPCATT_FOLLOW );
            CHECK( guy.is_walking_with() );
            CHECK( std::none_of( guy.backlog.begin(), guy.backlog.end(), []( const player_activity & a ) {
                return a.id() == ACT_CLOSE_TILE;
            } ) );
            CHECK( guy.name_and_activity() == guy.disp_name() );
        }
    }
}

TEST_CASE( "worker_closing_a_door_on_the_way_keeps_its_task", "[npc][behavior]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    zone_manager &mgr = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&mgr]() {
        mgr.clear();
        mgr.cache_data();
    } );
    get_player_character().setpos( here, tripoint_bub_ms( 45, 50, 0 ) );
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.rules.set_flag( ally_rule::close_doors );
    item axe( itype_ax );
    REQUIRE( guy.wield( axe ) );

    // long wall with one open door: the walk to the log goes through it
    const tripoint_bub_ms door( 52, 50, 0 );
    for( int y = 30; y <= 70; ++y ) {
        here.ter_set( tripoint_bub_ms( door.x(), y, 0 ), ter_t_wall );
    }
    // shopkeeper class restocks on spawn, stock can land in the doorway
    here.i_clear( door );
    here.ter_set( door, ter_t_door_o );
    const tripoint_bub_ms wood( 56, 50, 0 );
    here.i_clear( wood );
    here.add_item_or_charges( wood, item( itype_log ) );
    const tripoint_abs_ms wood_abs = here.get_abs( wood );
    mgr.add( "test_wood", zone_type_LOOT_WOOD, faction_your_followers, false, true,
             wood_abs, wood_abs );
    mgr.cache_data();
    here.build_map_cache( 0 );

    const auto log_at_wood = [&here, &wood]() {
        for( const item &it : here.i_at( wood ) ) {
            if( it.typeId() == itype_log ) {
                return true;
            }
        }
        return false;
    };
    const auto closing = []( const npc & n ) {
        return n.activity.id() == ACT_CLOSE_TILE;
    };
    const std::string task_verb = ACT_MULTIPLE_CHOP_PLANKS.obj().verb().translated();
    // until it reaches the log, the task waits for the walk and the NPC shows it
    const auto walk_to_the_task = [&]() {
        for( int turn = 0; turn < 30 && guy.activity.id() != ACT_CHOP_PLANKS; ++turn ) {
            run_npc_turn( guy );
            if( guy.has_destination() && !guy.activity ) {
                CAPTURE( turn, guy.pos_bub() );
                CHECK( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
                CHECK( guy.get_current_activity() == task_verb );
                CHECK( log_at_wood() );
            }
        }
    };
    const auto at_the_task = [&]() {
        CHECK( here.ter( door ) == ter_t_door_c );
        CHECK_FALSE( guy.has_effect( effect_npc_suspend ) );
        CHECK( guy.get_attitude() == NPCATT_ACTIVITY );
        CHECK_FALSE( guy.has_destination() );
        CHECK( square_dist( guy.pos_bub(), wood ) <= 1 );
        CHECK( guy.activity.id() == ACT_CHOP_PLANKS );
        CHECK_FALSE( log_at_wood() );
        CHECK( std::none_of( guy.backlog.begin(), guy.backlog.end(), []( const player_activity & a ) {
            return a.id() == ACT_CLOSE_TILE;
        } ) );
    };

    // "tell someone to work on" -> chopping logs into planks
    talk_function::do_chop_plank( guy );
    REQUIRE( guy.activity.id() == ACT_MULTIPLE_CHOP_PLANKS );
    // job plans walk, keeps only the task it walks to, once wielding the axe is paid for
    run_npc_turns( guy, 5, []( const npc & n ) {
        return n.has_destination();
    } );
    REQUIRE( guy.has_destination() );
    REQUIRE_FALSE( guy.activity );
    REQUIRE( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
    const std::vector<tripoint_bub_ms> &route = guy.get_auto_move_route();
    REQUIRE( std::find( route.begin(), route.end(), door ) != route.end() );

    WHEN( "walks through the open door to the log" ) {
        walk_to_the_task();
        THEN( "closes door on the way, starts job at the log" ) {
            at_the_task();
        }
    }
    WHEN( "game saved and loaded while closing the door on the way" ) {
        run_npc_turns( guy, 10, closing );
        REQUIRE( closing( guy ) );
        REQUIRE( guy.has_destination() );
        std::ostringstream os;
        JsonOut jsout( os );
        guy.serialize( jsout );
        guy.cancel_activity();
        guy.clear_destination();
        // loaded NPC starts without an id; the save brings it back
        guy.setID( character_id(), true );
        guy.deserialize( json_loader::from_string( os.str() ).get_object() );
        REQUIRE( closing( guy ) );
        REQUIRE( guy.has_destination() );
        REQUIRE( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
        walk_to_the_task();
        THEN( "finishes the close, walks on and starts the job at the log" ) {
            at_the_task();
        }
    }
    WHEN( "collapses asleep from exhaustion while closing the door on the way" ) {
        run_npc_turns( guy, 10, closing );
        REQUIRE( closing( guy ) );
        REQUIRE( guy.get_current_activity() == ACT_CLOSE_TILE.obj().verb().translated() );
        guy.set_sleepiness( sleepiness_levels::MASSIVE_SLEEPINESS );
        guy.check_needs_extremes();
        THEN( "sleeps with the close dropped and the walk ahead, and shows its task" ) {
            CHECK( guy.has_effect( effect_sleep ) );
            CHECK_FALSE( guy.activity );
            CHECK( guy.has_destination() );
            CHECK( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
            CHECK( guy.get_current_activity() == task_verb );
        }
    }
}

TEST_CASE( "builder_shoved_aside_keeps_its_build", "[npc][behavior][construction]" )
{
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    zone_manager &mgr = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&mgr]() {
        mgr.clear();
        mgr.cache_data();
    } );
    mgr.clear();
    get_avatar().setpos( here, tripoint_bub_ms( 54, 66, 0 ) );
    const tripoint_bub_ms site( 59, 60, 0 );
    const construction &half_wall = construction_constr_wall_half.obj();
    mgr.add( "Build Half Wall", zone_type_CONSTRUCTION_BLUEPRINT, faction_your_followers, false, true,
             here.get_abs( site ), here.get_abs( site ),
             make_shared_fast<blueprint_options>( "t_wall_half", half_wall.group, half_wall.id ) );
    partial_con pc;
    pc.id = half_wall.id;
    pc.counter = 7000000;
    here.partial_con_set( site, pc );

    const auto follower_at = [&here]( const tripoint_bub_ms & pos ) -> npc & {
        npc &guy = spawn_npc( pos.xy(), "test_talker" );
        clear_character( guy, true );
        guy.setpos( here, pos );
        guy.set_fac( faction_your_followers );
        guy.set_attitude( NPCATT_FOLLOW );
        guy.set_mission( NPC_MISSION_NULL );
        guy.rules.set_flag( ally_rule::close_doors );
        return guy;
    };
    npc &builder = follower_at( tripoint_bub_ms( 58, 61, 0 ) );
    builder.set_skill_level( skill_fabrication, 2 );
    REQUIRE( builder.i_add( item( itype_hammer ) ) );
    REQUIRE( builder.i_add( item( itype_bow_saw ) ) );
    talk_function::do_construction( builder );
    builder.assign_activity( build_construction_activity_actor( here.get_abs( site ) ) );
    REQUIRE( builder.activity.id() == ACT_BUILD );
    REQUIRE( builder.get_attitude() == NPCATT_ACTIVITY );
    const tripoint_bub_ms start = builder.pos_bub();

    GIVEN( "builder on plain ground" ) {
        here.build_map_cache( 0 );
        WHEN( "another follower walks into builder's tile" ) {
            npc &walker = follower_at( tripoint_bub_ms( 59, 62, 0 ) );
            here.build_map_cache( 0 );
            walker.set_moves( 100 );
            walker.move_to( start );
            REQUIRE( builder.pos_bub() != start );
            THEN( "builder steps aside and keeps building" ) {
                CHECK( builder.activity.id() == ACT_BUILD );
                run_npc_turns( builder, 8 );
                CHECK( builder.activity.id() == ACT_BUILD );
                CHECK( builder.get_attitude() == NPCATT_ACTIVITY );
                CHECK( std::any_of( builder.backlog.begin(), builder.backlog.end(),
                []( const player_activity & a ) {
                    return a.id() == ACT_MULTIPLE_CONSTRUCTION;
                } ) );
            }
        }
    }
    GIVEN( "builder in an open doorway" ) {
        // shopkeeper class restocks on spawn; stock in doorway blocks the close
        here.i_clear( start );
        here.ter_set( start, ter_t_door_o );
        here.build_map_cache( 0 );
        WHEN( "steps out of the doorway" ) {
            builder.set_moves( 100 );
            builder.move_away_from( tripoint_bub_ms( 59, 62, 0 ), true );
            REQUIRE( builder.pos_bub() != start );
            THEN( "closes the door behind itself" ) {
                CHECK( builder.activity.id() == ACT_CLOSE_TILE );
                run_npc_turns( builder, 8, []( const npc & n ) {
                    return n.activity.id() != ACT_CLOSE_TILE;
                } );
                CHECK( here.ter( start ) == ter_t_door_c );
            }
        }
    }
}

TEST_CASE( "worker_eating_on_the_way_finishes_the_meal_and_walks_on", "[npc][needs][food]" )
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    get_weather().forced_temperature = 20_C;
    map &here = get_map();
    zone_manager &mgr = zone_manager::get_manager();
    on_out_of_scope clear_zones( [&mgr]() {
        mgr.clear();
        mgr.cache_data();
    } );
    get_player_character().setpos( here, tripoint_bub_ms( 45, 50, 0 ) );
    npc &guy = spawn_npc( { 50, 50 }, "test_talker" );
    clear_character( guy, true );
    guy.setpos( here, tripoint_bub_ms( 50, 50, 0 ) );
    guy.set_fac( faction_your_followers );
    guy.worn.wear_item( guy, item( itype_backpack ), false, false );
    item axe( itype_ax );
    REQUIRE( guy.wield( axe ) );
    REQUIRE( guy.i_add( item( itype_orange ) ) );
    guy.stomach.empty();
    guy.guts.empty();

    const tripoint_bub_ms wood( 56, 50, 0 );
    here.i_clear( wood );
    here.add_item_or_charges( wood, item( itype_log ) );
    const tripoint_abs_ms wood_abs = here.get_abs( wood );
    mgr.add( "test_wood", zone_type_LOOT_WOOD, faction_your_followers, false, true,
             wood_abs, wood_abs );
    mgr.cache_data();
    here.build_map_cache( 0 );

    talk_function::do_chop_plank( guy );
    REQUIRE( guy.activity.id() == ACT_MULTIPLE_CHOP_PLANKS );
    run_npc_turns( guy, 5, []( const npc & n ) {
        return n.has_destination();
    } );
    REQUIRE( guy.has_destination() );
    REQUIRE_FALSE( guy.activity );
    REQUIRE( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
    const std::string task_verb = ACT_MULTIPLE_CHOP_PLANKS.obj().verb().translated();

    GIVEN( "worker on the way to its task starts eating an orange from its pack" ) {
        const std::vector<item *> oranges = guy.items_with( []( const item & it ) {
            return it.typeId() == itype_orange;
        } );
        REQUIRE( oranges.size() == 1 );
        REQUIRE( guy.start_eating( item_location( guy, oranges.front() ) ) );
        REQUIRE( guy.activity.id() == ACT_CONSUME );
        REQUIRE( guy.has_destination() );
        const tripoint_bub_ms meal_spot = guy.pos_bub();
        WHEN( "it takes its turns" ) {
            const int meal_turns = run_npc_turns( guy, 100, []( const npc & n ) {
                return !n.is_eating();
            } );
            THEN( "eats the orange over several turns where it stands" ) {
                CHECK( meal_turns > 1 );
                CHECK_FALSE( guy.is_eating() );
                CHECK( guy.amount_of( itype_orange ) == 0 );
                CHECK( guy.stomach.get_calories() > 0 );
                CHECK( guy.pos_bub() == meal_spot );
                CHECK_FALSE( guy.has_effect( effect_npc_suspend ) );
                AND_THEN( "walk and task are still ahead, and it shows the task" ) {
                    CHECK( guy.has_destination() );
                    CHECK( guy.get_destination_activity().id() == ACT_MULTIPLE_CHOP_PLANKS );
                    CHECK( guy.get_current_activity() == task_verb );
                    AND_THEN( "walks on and starts the job at the log" ) {
                        run_npc_turns( guy, 30, []( const npc & n ) {
                            return n.activity.id() == ACT_CHOP_PLANKS;
                        } );
                        CHECK_FALSE( guy.has_effect( effect_npc_suspend ) );
                        CHECK_FALSE( guy.has_destination() );
                        CHECK( square_dist( guy.pos_bub(), wood ) <= 1 );
                        CHECK( guy.activity.id() == ACT_CHOP_PLANKS );
                    }
                }
            }
        }
    }
}

TEST_CASE( "closing_a_car_door_after_the_car_moved_on_ends_quietly", "[npc][vehicle]" )
{
    clear_map_without_vision();
    clear_avatar();
    clear_vehicles();
    map &here = get_map();
    get_player_character().setpos( here, tripoint_bub_ms( 30, 30, 0 ) );
    npc &guy = spawn_npc( { 50, 60 }, "test_talker" );
    clear_character( guy, true );
    // spawn_npc can shift the map: place the car only after it
    vehicle *veh = here.add_vehicle( vehicle_prototype_test_rv, tripoint_bub_ms( 50, 50, 0 ),
                                     0_degrees, 100, veh_spawn_status::UNDAMAGED );
    REQUIRE( veh != nullptr );
    std::optional<tripoint_bub_ms> seat;
    std::optional<tripoint_bub_ms> door;
    for( const vpart_reference &vp : veh->get_all_parts() ) {
        if( vp.mount_pos() == point_rel_ms( 0, 2 ) ) {
            seat = veh->bub_part_pos( here, vp.part() );
        } else if( vp.mount_pos() == point_rel_ms( 0, 3 ) ) {
            door = veh->bub_part_pos( here, vp.part() );
        }
    }
    REQUIRE( seat );
    REQUIRE( door );
    guy.setpos( here, *seat );
    here.board_vehicle( *seat, &guy );
    REQUIRE( guy.in_vehicle );
    const std::optional<vpart_reference> door_part = here.veh_at( *door ).part_with_feature( "OPENABLE",
            true );
    REQUIRE( door_part );
    veh->open( here, door_part->part_index() );

    guy.assign_activity( close_tile_activity_actor( *door ) );
    REQUIRE( guy.activity );

    WHEN( "car drives off before door is closed" ) {
        for( int step = 0; step < 10; ++step ) {
            veh->precalc_mounts( 1, veh->face.dir(), veh->pivot_point( here ) );
            REQUIRE( here.displace_vehicle( *veh, tripoint_rel_ms::east ) );
        }
        REQUIRE_FALSE( here.veh_at( *door ) );
        run_npc_turn( guy );
        THEN( "the attempt ends" ) {
            CHECK_FALSE( guy.activity );
        }
    }
    WHEN( "car doesn't move" ) {
        run_npc_turn( guy );
        THEN( "door closed" ) {
            CHECK_FALSE( veh->part( door_part->part_index() ).open );
        }
    }
}
