#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "options.h"
#include "json.h"
#include "json_loader.h"
#include "llm_prompt_sections.h"
#include "string_formatter.h"
#include "translation.h"
#include "type_id.h"

static const option_slider_id option_slider_test_world_difficulty( "test_world_difficulty" );

TEST_CASE( "option_slider_test", "[option]" )
{
    options_manager::options_container opts = get_options().get_world_defaults();
    options_manager::options_container old_opts = opts;

    // Simple reused variables, for ease of updating the test.
    const int num_slider_options = 7;
    const int level_of_last_slider = num_slider_options - 1;

    const option_slider &slider = option_slider_test_world_difficulty.obj();
    REQUIRE( slider.count() == num_slider_options );

    // check reordering
    for( int i = 0; i < num_slider_options; i++ ) {
        REQUIRE( slider.level_name( i ).translated() == string_format( "TEST %d", i ) );
    }

    const std::map<std::string, std::string> expected_default_lvl3 {
        { "MONSTER_SPEED", "100%" },
        { "MONSTER_RESILIENCE", "100%" },
        { "SPAWN_DENSITY", "1.00" },
        { "EVOLUTION_INVERSE_MULTIPLIER", "1.00" },
        { "ITEM_SPAWNRATE", "1.00" },
        { "ETERNAL_SEASON", "false" },
        { "ETERNAL_TIME_OF_DAY", "normal" }
    };

    const std::map<std::string, std::string> expected_highest_difficulty_lvl6 {
        { "MONSTER_SPEED", "120%" },
        { "MONSTER_RESILIENCE", "200%" },
        { "SPAWN_DENSITY", "3.00" },
        { "EVOLUTION_INVERSE_MULTIPLIER", "0.75" },
        { "ITEM_SPAWNRATE", "0.50" },
        { "ETERNAL_SEASON", "true" },
        { "ETERNAL_TIME_OF_DAY", "night" }
    };

    // check defaults
    int checked = 0;
    for( const auto &opt : opts ) {
        CHECK( opt.second == old_opts.at( opt.first ) );
        const auto iter = expected_default_lvl3.find( opt.first );
        if( iter != expected_default_lvl3.end() ) {
            CAPTURE( opt.first );
            CAPTURE( opt.second.getType() );
            CHECK( opt.second.getValue() == iter->second );
            checked++;
        }
    }
    CHECK( checked == num_slider_options );

    // check modified
    slider.apply_opts( level_of_last_slider, opts );
    checked = 0;
    for( const auto &opt : opts ) {
        const auto iter = expected_highest_difficulty_lvl6.find( opt.first );
        if( iter != expected_highest_difficulty_lvl6.end() ) {
            CAPTURE( opt.first );
            CAPTURE( opt.second.getType() );
            CHECK( opt.second.getValue() == iter->second );
            checked++;
        }
    }
    CHECK( checked == num_slider_options );

    // check defaults
    slider.apply_opts( 3, opts );
    checked = 0;
    for( const auto &opt : opts ) {
        CHECK( opt.second == old_opts.at( opt.first ) );
        const auto iter = expected_default_lvl3.find( opt.first );
        if( iter != expected_default_lvl3.end() ) {
            CAPTURE( opt.first );
            CAPTURE( opt.second.getType() );
            CHECK( opt.second.getValue() == iter->second );
            checked++;
        }
    }
    CHECK( checked == num_slider_options );
}

TEST_CASE( "options_manager_reinitializes_options_and_groups", "[option]" )
{
    // Exercise registry reconstruction without replacing the caller's live values.
    options_manager opts = get_options();
    std::map<std::string, std::pair<std::string, std::string>> first_definitions;
    for( int i = 0; i < 2; ++i ) {
        opts.init();
        REQUIRE( opts.has_option( "AUTO_PICKUP" ) );
        const options_manager::cOpt &auto_pickup = opts.get_option( "AUTO_PICKUP" );
        CHECK( auto_pickup.getType() == "bool" );
        CHECK( auto_pickup.getValue() == "false" );
        CHECK( auto_pickup.getPage() == "general" );
        REQUIRE( opts.has_option( "AUTO_PICKUP_WEIGHT_LIMIT" ) );
        const options_manager::cOpt &weight_limit = opts.get_option( "AUTO_PICKUP_WEIGHT_LIMIT" );
        CHECK( weight_limit.getType() == "int" );
        CHECK( weight_limit.getValue() == "0" );
        CHECK( weight_limit.getPage() == "general" );
        std::map<std::string, std::pair<std::string, std::string>> definitions;
        for( const auto &entry : opts.get_raw_options() ) {
            definitions.emplace( entry.first, std::make_pair( entry.second.getType(),
                                 entry.second.getValue( true ) ) );
        }
        if( i == 0 ) {
            first_definitions = definitions;
        } else {
            CHECK( definitions == first_definitions );
        }
        // init reconstructs defaults; loading saved values is a separate owner.
        opts.get_option( "AUTO_PICKUP" ).setValue( "true" );
    }
    std::ostringstream saved;
    JsonOut writer( saved );
    opts.serialize( writer );
    options_manager loaded = get_options();
    loaded.init();
    loaded.deserialize( json_loader::from_string( saved.str() ).get_array() );
    CHECK( loaded.get_option( "AUTO_PICKUP" ).value_as<bool>() );
    CHECK( loaded.has_option( "ITEM_HEALTH" ) );
    CHECK( loaded.get_option( "AUTO_PICKUP_WEIGHT_LIMIT" ).getPage() == "general" );
}

TEST_CASE( "old_llm_sampling_options_do_not_return_when_loading_saved_configuration",
           "[option][llm_intent][api_sampling_defaults]" )
{
    options_manager opts = get_options();
    opts.init();
    CHECK_FALSE( opts.has_option( "LLM_INTENT_TEMPERATURE" ) );
    CHECK_FALSE( opts.has_option( "LLM_INTENT_TOP_P" ) );
    opts.deserialize( json_loader::from_string( R"([
        {"name":"LLM_INTENT_TEMPERATURE","value":"0.60"},
        {"name":"LLM_INTENT_TOP_P","value":"0.90"},
        {"name":"LLM_INTENT_API_MODEL","value":"gpt-6-luna"},
        {"name":"LLM_INTENT_MAX_PROMPT_LEN","value":"4096"}
    ])" ).get_array() );
    CHECK_FALSE( opts.has_option( "LLM_INTENT_TEMPERATURE" ) );
    CHECK_FALSE( opts.has_option( "LLM_INTENT_TOP_P" ) );
    CHECK( opts.get_option( "LLM_INTENT_API_MODEL" ).getValue() == "gpt-6-luna" );
    CHECK_FALSE( opts.has_option( "LLM_INTENT_MAX_PROMPT_LEN" ) );
    std::ostringstream saved;
    JsonOut writer( saved );
    opts.serialize( writer );
    CHECK( saved.str().find( "LLM_INTENT_TEMPERATURE" ) == std::string::npos );
    CHECK( saved.str().find( "LLM_INTENT_TOP_P" ) == std::string::npos );
}

TEST_CASE( "only optional prompt cells are settings and each survives a reload",
           "[option][llm_prompt]" )
{
    using llm_prompt::cell;
    using llm_prompt::conversation;
    options_manager opts = get_options();
    opts.init();
    opts.deserialize( json_loader::from_string(
                          R"([{"name":"LLM_INTENT_BACKEND","value":"openvino"}])" ).get_array() );
    std::set<std::string> changed;
    for( const auto *part : llm_prompt::sections ) {
        for( const auto &col : llm_prompt::columns ) {
            const std::string name = part->option( col.kind );
            CAPTURE( name );
            if( part->policy( col.kind ) != cell::optional ) {
                CHECK_FALSE( opts.has_option( name ) );
                CHECK( part->enabled( col.kind ) == ( part->policy( col.kind ) == cell::fixed ) );
                continue;
            }
            REQUIRE( opts.has_option( name ) );
            options_manager::cOpt &opt = opts.get_option( name );
            CHECK( opt.getPage() == "llm" );
            CHECK( opt.value_as<bool>() );
            opt.setNext();
            REQUIRE( changed.insert( name ).second );
        }
    }
    std::ostringstream saved;
    JsonOut writer( saved );
    opts.serialize( writer );
    options_manager loaded = get_options();
    loaded.init();
    loaded.deserialize( json_loader::from_string( saved.str() ).get_array() );
    for( const std::string &name : changed ) {
        CAPTURE( name );
        CHECK_FALSE( loaded.get_option( name ).value_as<bool>() );
    }
    CHECK( loaded.get_option( "LLM_INTENT_BACKEND" ).getValue() == "openvino" );
    CHECK( llm_prompt::local_map.policy( conversation::follower ) == cell::fixed );
    CHECK( llm_prompt::overmap.policy( conversation::radio ) == cell::fixed );
    CHECK( llm_prompt::inventory.policy( conversation::in_person ) == cell::unavailable );
    CHECK( llm_prompt::actions.policy( conversation::ambient ) == cell::unavailable );
}
