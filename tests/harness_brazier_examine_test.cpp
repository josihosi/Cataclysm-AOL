#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "avatar.h"
#include "action.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cached_options.h"
#include "coordinates.h"
#include "game.h"
#include "faction_ui.h"
#include "iexamine.h"
#include "imgui/imgui.h"
#include "input_context.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "npc.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "semantic_surface.h"
#include "type_id.h"

std::string openclaw_harness_visible_local_facts( const map &here,
        const tripoint_bub_ms &avatar_pos, int radius, bool include_unknown, bool include_identity );

namespace
{

class scoped_imgui_context
{
    public:
        scoped_imgui_context() : owns_context( ImGui::GetCurrentContext() == nullptr ) {
            if( owns_context ) {
                ImGui::CreateContext();
                ImGuiIO &io = ImGui::GetIO();
                io.DisplaySize = ImVec2( 800.0f, 600.0f );
                io.DeltaTime = 1.0f / 60.0f;
                io.Fonts->AddFontDefault();
                io.Fonts->Build();
                ImGui::NewFrame();
            }
        }

        ~scoped_imgui_context() {
            if( owns_context ) {
                ImGui::EndFrame();
                ImGui::DestroyContext();
            }
        }

    private:
        bool owns_context;
};

struct fireplace_menu_observation {
    std::vector<semantic_action_descriptor> actions;
    bool extinguish_enabled = false;
    bool extinguish_advertised = false;
    bool selection_submitted = false;
};

fireplace_menu_observation examine_brazier_menu( avatar &you, const tripoint_bub_ms &brazier,
        const std::string &selection = "" )
{
    scoped_imgui_context imgui;
    semantic_surface_manager manager( "brazier-examine-test" );
    semantic_surface_manager_session session( manager );
    fireplace_menu_observation result;
    manager.set_descriptor_observer( [&manager, &result, &selection](
    const semantic_surface_descriptor & descriptor ) {
        if( descriptor.kind != "menu" || descriptor.payload.find( "text" ) == descriptor.payload.end() ||
            descriptor.payload.at( "text" ) != "Select an action" ) {
            return;
        }
        result.actions = descriptor.valid_actions;
        const auto extinguish = std::find_if( descriptor.valid_actions.begin(),
        descriptor.valid_actions.end(), []( const semantic_action_descriptor & action ) {
            return action.id == "menu.choose" && action.label == "Extinguish fire";
        } );
        result.extinguish_advertised = extinguish != descriptor.valid_actions.end();
        result.extinguish_enabled = result.extinguish_advertised && extinguish->enabled;
        if( result.selection_submitted ) {
            return;
        }
        const semantic_action_descriptor *choice = nullptr;
        const auto requested = std::find_if( result.actions.begin(), result.actions.end(),
        [&selection]( const semantic_action_descriptor & action ) {
            return action.id == "menu.choose" && action.enabled && action.label == selection;
        } );
        if( requested != result.actions.end() ) {
            choice = &*requested;
        } else {
            const auto cancel = std::find_if( descriptor.valid_actions.begin(),
            descriptor.valid_actions.end(), []( const semantic_action_descriptor & action ) {
                return action.id == "menu.cancel";
            } );
            if( cancel != descriptor.valid_actions.end() ) {
                choice = &*cancel;
            }
        }
        if( choice != nullptr ) {
            result.selection_submitted = true;
            manager.submit_request( { manager.run_id(), descriptor.surface_id, descriptor.frame_id,
                                      "test-brazier-choice", choice->id,
                                      choice->stable_id.empty() ? std::nullopt :
                                      std::optional<std::string>( choice->stable_id ), {} } );
        }
    } );
    iexamine::fireplace( you, brazier );
    return result;
}

} // namespace

TEST_CASE( "faction manager semantic controls reject stale actors and return",
           "[semantic_surface][harness][faction_manager]" )
{
    input_context unregistered( "faction-manager-unregistered" );
    const auto missing = openclaw_harness_world_actions( unregistered );
    CHECK( std::none_of( missing.begin(), missing.end(), []( const auto & action ) {
        return action.first == "world.factions";
    } ) );
    const auto available = openclaw_harness_world_actions( get_default_mode_input_context() );
    CHECK( std::count_if( available.begin(), available.end(), []( const auto & action ) {
        return action.first == "world.factions" && action.second == "factions";
    } ) == 1 );

    clear_avatar();
    clear_map();
    clear_npcs();
    npc &follower = spawn_npc( tripoint_bub_ms( 61, 60, 0 ).xy(), "thug" );
    get_avatar().setpos( get_map(), tripoint_bub_ms( 60, 60, 0 ), false );
    g->add_npc_follower( follower.getID() );
    on_out_of_scope cleanup( [&]() {
        g->remove_npc_follower( follower.getID() );
        clear_npcs();
    } );
    const std::string actor_id = std::to_string( follower.getID().get_value() );
    scoped_imgui_context imgui;
    semantic_surface_manager manager( "faction-manager-test" );
    semantic_surface_manager_session session( manager );
    std::vector<semantic_action_receipt> receipts;
    manager.set_descriptor_observer( [&]( const semantic_surface_descriptor & descriptor ) {
        if( descriptor.kind != "faction_manager" ) {
            return;
        }
        CHECK( descriptor.payload.at( "native_owner" ) == "FACTION_MANAGER" );
        const auto contact = std::find_if( descriptor.valid_actions.begin(), descriptor.valid_actions.end(),
        [&]( const auto & action ) {
            return action.id == "faction_manager.contact" && action.stable_id == actor_id;
        } );
        REQUIRE( contact != descriptor.valid_actions.end() );
        CHECK( contact->enabled );
        g->remove_npc_follower( follower.getID() );
        REQUIRE( manager.submit_request( { manager.run_id(), descriptor.surface_id, "old-frame", "stale",
                                           "faction_manager.contact", actor_id, {} } ) );
        REQUIRE( manager.submit_request( { manager.run_id(), descriptor.surface_id, descriptor.frame_id,
                                           "removed", "faction_manager.contact", actor_id, {} } ) );
        REQUIRE( manager.submit_request( { manager.run_id(), descriptor.surface_id, descriptor.frame_id,
                                           "close", "faction_manager.close", std::nullopt, {} } ) );
    } );
    manager.set_receipt_observer( [&]( const semantic_action_receipt & receipt ) {
        receipts.push_back( receipt );
    } );
    std::string old_world_frame;
    {
        semantic_surface_scope world( manager, "world", "World" );
        old_world_frame = manager.top()->frame_id;
        REQUIRE( manager.withhold_parent_authority_until_recreated( world.surface_id() ) );
        faction_ui ui;
        CHECK_FALSE( ui.execute() );
        CHECK_FALSE( manager.top().has_value() );
    }
    REQUIRE( receipts.size() == 3 );
    CHECK( receipts[0].rejection_reason == "stale_frame" );
    CHECK( receipts[1].rejection_reason == "stale_or_unavailable_follower" );
    CHECK( receipts[2].accepted );
    CHECK_FALSE( manager.top().has_value() );
    semantic_surface_scope returned_world( manager, "world", "World" );
    REQUIRE( manager.top().has_value() );
    CHECK( manager.top()->frame_id != old_world_frame );
}

TEST_CASE( "semantic World advertises native Examine registered in DEFAULTMODE",
           "[semantic_surface][harness][brazier]" )
{
    const input_context context = get_default_mode_input_context();
    REQUIRE( context.is_registered_action( "examine" ) );
    const std::vector<std::pair<std::string, std::string>> actions =
                openclaw_harness_world_actions( context );
    const auto examine = std::find_if( actions.begin(), actions.end(),
    []( const std::pair<std::string, std::string> &action ) {
        return action.first == "world.examine";
    } );
    REQUIRE( examine != actions.end() );
    CHECK( examine->second == "examine" );
}

TEST_CASE( "semantic World exposes only registered native vehicle controls",
           "[semantic_surface][harness][vehicle]" )
{
    input_context unregistered( "vehicle-controls-unregistered" );
    const auto missing = openclaw_harness_world_actions( unregistered );
    CHECK( std::none_of( missing.begin(), missing.end(), []( const auto & action ) {
        return action.first == "world.control_vehicle";
    } ) );
    const input_context context = get_default_mode_input_context();
    REQUIRE( context.is_registered_action( "control_vehicle" ) );
    const auto actions = openclaw_harness_world_actions( context );
    CHECK( std::count_if( actions.begin(), actions.end(), []( const auto & action ) {
        return action.first == "world.control_vehicle" && action.second == "control_vehicle";
    } ) == 1 );
}

TEST_CASE( "brazier semantic Examine uses the native fire menu and state",
           "[semantic_surface][harness][brazier]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms brazier = you.pos_bub( here ) + tripoint::east;
    here.furn_set( brazier, furn_id( "f_brazier" ) );

    SECTION( "lit brazier with a bash-capable item offers and completes extinguishing" ) {
        you.i_add( item( itype_id( "screwdriver" ) ), false );
        REQUIRE( here.add_field( brazier, fd_fire, 1 ) );
        const fireplace_menu_observation menu = examine_brazier_menu( you, brazier, "Extinguish fire" );
        CHECK( menu.extinguish_advertised );
        CHECK( menu.extinguish_enabled );
        CHECK_FALSE( here.has_field_at( brazier, fd_fire ) );
    }

    SECTION( "unlit brazier has no extinguish choice" ) {
        const fireplace_menu_observation menu = examine_brazier_menu( you, brazier );
        CHECK_FALSE( menu.extinguish_advertised );
        CHECK_FALSE( here.has_field_at( brazier, fd_fire ) );
    }

    SECTION( "lit brazier without a bash-capable item disables extinguishing" ) {
        REQUIRE( here.add_field( brazier, fd_fire, 1 ) );
        const fireplace_menu_observation menu = examine_brazier_menu( you, brazier );
        const auto disabled = std::find_if( menu.actions.begin(), menu.actions.end(),
        []( const semantic_action_descriptor & action ) {
            return action.id == "menu.choose" && action.label == "Extinguish fire (bashing item required)";
        } );
        REQUIRE( disabled != menu.actions.end() );
        CHECK_FALSE( disabled->enabled );
        CHECK( here.has_field_at( brazier, fd_fire ) );
    }
}

TEST_CASE( "brazier Examine lights the fire with an available lighter",
           "[semantic_surface][harness][brazier][firestarter]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms brazier = you.pos_bub( here ) + tripoint::east;
    here.furn_set( brazier, furn_id( "f_brazier" ) );
    here.add_item_or_charges( brazier, item( itype_id( "2x4" ) ) );
    REQUIRE( here.is_flammable( brazier ) );
    REQUIRE_FALSE( here.has_field_at( brazier, fd_fire ) );

    const itype_id lighter( "lighter" );
    item *source = nullptr;
    SECTION( "a lighter in a pocket alongside an empty one" ) {
        REQUIRE( you.wear_item( item( itype_id( "jeans" ) ), false ) );
        you.i_add( tool_with_ammo( lighter, 0 ) );
        item_location loc = you.i_add( tool_with_ammo( lighter, 5 ) );
        REQUIRE( loc.has_parent() );
        source = &*loc;
    }
    SECTION( "a lighter on a nearby tile" ) {
        source = &here.add_item_or_charges( you.pos_bub( here ) + tripoint::west,
                                            tool_with_ammo( lighter, 5 ) );
    }
    SECTION( "an empty carried lighter and a full one in the brazier cannot light it" ) {
        REQUIRE( you.wear_item( item( itype_id( "jeans" ) ), false ) );
        item_location empty = you.i_add( tool_with_ammo( lighter, 0 ) );
        REQUIRE( empty->ammo_remaining() == 0 );
        here.add_item_or_charges( brazier, tool_with_ammo( lighter, 5 ) );
    }

    const fireplace_menu_observation menu = examine_brazier_menu( you, brazier, "Start a fire" );
    const auto light = std::find_if( menu.actions.begin(), menu.actions.end(),
    []( const semantic_action_descriptor & action ) {
        return action.id == "menu.choose" && action.label.find( "Start a fire" ) == 0;
    } );
    REQUIRE( light != menu.actions.end() );
    REQUIRE( light->enabled == ( source != nullptr ) );
    if( !source ) {
        CHECK( you.activity.is_null() );
        CHECK_FALSE( here.has_field_at( brazier, fd_fire ) );
        return;
    }
    for( int turns = 0; !you.activity.is_null() && turns < 1000; ++turns ) {
        you.set_moves( you.get_speed() );
        you.activity.do_turn( you );
    }
    REQUIRE( you.activity.is_null() );
    CHECK( here.has_field_at( brazier, fd_fire ) );
    CHECK( source->ammo_remaining() == 4 );
}

TEST_CASE( "native Examine direction selection cannot reach a non-adjacent brazier",
           "[semantic_surface][harness][brazier]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms player = you.pos_bub( here );
    const tripoint_bub_ms remote_brazier = player + tripoint_rel_ms( 3, 0, 0 );
    here.furn_set( remote_brazier, furn_id( "f_brazier" ) );

    semantic_surface_manager manager( "brazier-adjacency-test" );
    semantic_surface_manager_session session( manager );
    bool direction_selected = false;
    manager.set_descriptor_observer( [&manager, &direction_selected](
    const semantic_surface_descriptor & descriptor ) {
        if( direction_selected || descriptor.kind != "direction" ) {
            return;
        }
        direction_selected = true;
        const auto east = std::find_if( descriptor.valid_actions.begin(),
        descriptor.valid_actions.end(), []( const semantic_action_descriptor & action ) {
            return action.id == "direction.choose" && action.stable_id == "east" && action.enabled;
        } );
        REQUIRE( east != descriptor.valid_actions.end() );
        manager.submit_request( { manager.run_id(), descriptor.surface_id, descriptor.frame_id,
                                  "select-east", east->id, east->stable_id, {} } );
    } );

    const std::optional<tripoint_bub_ms> selected = choose_adjacent_highlight( here, player,
            "Examine terrain or furniture where?", "There is nothing that can be examined nearby.",
    [&remote_brazier]( const tripoint_bub_ms & candidate ) {
        return candidate == remote_brazier;
    }, false, false );
    CHECK( direction_selected );
    CHECK_FALSE( selected.has_value() );
}

TEST_CASE( "avatar-visible minimap reports local passability and brazier state only for clear tiles",
           "[semantic_surface][harness][brazier][minimap]" )
{
    clear_avatar();
    clear_map_with_vision();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms player = you.pos_bub( here );
    for( int dy = -2; dy <= 2; ++dy ) {
        here.ter_set( player + tripoint_rel_ms( 1, dy, 0 ), ter_id( "t_brick_wall" ) );
    }
    here.ter_set( player + tripoint::south, ter_id( "t_door_c" ) );
    const tripoint_bub_ms brazier = player + tripoint::west;
    here.furn_set( brazier, furn_id( "f_brazier" ) );
    REQUIRE( here.add_field( brazier, fd_fire, 1 ) );
    set_time_to_day();
    here.invalidate_map_cache( player.z() );
    here.build_map_cache( player.z(), true );
    here.invalidate_visibility_cache();
    here.update_visibility_cache( player.z() );

    const JsonArray cells = json_loader::from_string(
                                openclaw_harness_visible_local_facts( here, player, 2, true, false ) );
    bool saw_player = false;
    bool saw_wall = false;
    bool saw_door = false;
    bool saw_brazier = false;
    bool saw_unknown = false;
    for( const JsonObject cell : cells ) {
        cell.allow_omitted_members();
        const int dx = cell.get_int( "dx" );
        const int dy = cell.get_int( "dy" );
        if( dx == 2 && dy == 0 ) {
            CHECK( cell.get_string( "visibility" ) == "unknown" );
            CHECK_FALSE( cell.has_member( "terrain" ) );
            CHECK_FALSE( cell.has_member( "passable" ) );
            CHECK_FALSE( cell.has_member( "furniture" ) );
            CHECK_FALSE( cell.has_member( "fields" ) );
            saw_unknown = true;
        } else if( dx == 0 && dy == 0 ) {
            CHECK( cell.get_string( "visibility" ) == "clear" );
            CHECK( cell.get_bool( "passable" ) );
            saw_player = true;
        } else if( dx == 1 && dy == 0 ) {
            CHECK( cell.get_string( "visibility" ) == "clear" );
            CHECK_FALSE( cell.get_bool( "passable" ) );
            CHECK( cell.get_string( "terrain" ) == here.tername( player + tripoint::east ) );
            saw_wall = true;
        } else if( dx == 0 && dy == 1 ) {
            CHECK( cell.get_string( "visibility" ) == "clear" );
            CHECK_FALSE( cell.get_bool( "passable" ) );
            CHECK( cell.get_string( "terrain" ) == here.tername( player + tripoint::south ) );
            saw_door = true;
        } else if( dx == -1 && dy == 0 ) {
            CHECK( cell.get_string( "visibility" ) == "clear" );
            CHECK( cell.get_string( "furniture" ) == "f_brazier" );
            const JsonArray fields = cell.get_array( "fields" );
            REQUIRE( fields.size() == 1 );
            CHECK( fields.get_string( 0 ) == "fd_fire" );
            saw_brazier = true;
        }
    }
    CHECK( saw_player );
    CHECK( saw_wall );
    CHECK( saw_door );
    CHECK( saw_brazier );
    CHECK( saw_unknown );
}
