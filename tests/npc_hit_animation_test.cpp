#if defined(TILES)

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "avatar_action.h"
#include "cached_options.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "cata_tiles.h"
#include "damage.h"
#include "do_turn.h"
#include "game.h"
#include "input.h"
#include "input_context.h"
#include "map_helpers.h"
#include "map_helpers_tests.h"
#include "monster.h"
#include "npc_combat_helpers.h"
#include "options.h"
#include "options_helpers.h"
#include "output.h"
#include "panels.h"
#include "player_activity.h"
#include "ranged.h"
#include "rng.h"
#include "sdl_renderer_recovery.h"
#include "sdltiles.h"
#include "ui_manager.h"
#include "viewer.h"
#include "worldfactory.h"

static const damage_type_id damage_pure( "pure" );
static const efftype_id effect_sleep( "sleep" );
static const faction_id faction_hells_raiders( "hells_raiders" );
static const faction_id faction_your_followers( "your_followers" );
static const itype_id itype_knife_large( "knife_large" );
static const ter_str_id ter_t_floor( "t_floor" );
static const ter_str_id ter_t_open_air( "t_open_air" );
static const weather_type_id weather_sunny( "sunny" );

namespace
{
using renderer_test = renderer_recovery_test_support;
using clock_type = std::chrono::steady_clock;

struct hit_display {
    software_render_fixture renderer;
    restore_on_out_of_scope<std::shared_ptr<cata_tiles>> restore_tiles{ tilecontext };
    restore_on_out_of_scope<bool> restore_use_tiles{ use_tiles };
    restore_on_out_of_scope<bool> restore_test_mode{ test_mode };
    // The main UI resize callback changes the origin used even by tiny
    // renderer fixtures that have no HUD of their own.
    restore_on_out_of_scope<int> origin_x{ POSX };
    restore_on_out_of_scope<int> origin_y{ POSY };
    restore_on_out_of_scope<int> terrain_width{ TERRAIN_WINDOW_WIDTH };
    restore_on_out_of_scope<int> terrain_height{ TERRAIN_WINDOW_HEIGHT };
    restore_on_out_of_scope<int> term_width{ TERRAIN_WINDOW_TERM_WIDTH };
    restore_on_out_of_scope<int> term_height{ TERRAIN_WINDOW_TERM_HEIGHT };
    restore_on_out_of_scope<tripoint_bub_ms> view{ g->ter_view_p };
    restore_on_out_of_scope<catacurses::window> terrain{ g->w_terrain };
    restore_on_out_of_scope<catacurses::window> minimap{ g->w_minimap };
    restore_on_out_of_scope<catacurses::window> pixel_minimap{ g->w_pixel_minimap };
    restore_on_out_of_scope<panel_manager> panels{ panel_manager::get_manager() };
    shared_ptr_fast<ui_adaptor> ui;
    int redraws = 0;
    shared_ptr_fast<game::draw_callback_t> counter;

    hit_display() {
        REQUIRE( renderer.available() );
        renderer_test::setup_software_ui();
        const renderer_texture_generations gens = renderer_coordinator.texture_generations();
        const auto ts = renderer_test::fetch_cached_bundle( "ASCIITiles",
                        get_option<std::string>( "MEMORY_MAP_MODE" ),
                        gens.instance, gens.textures );
        REQUIRE( ts );
        tilecontext = renderer_test::make_test_tiles( ts );
        tilecontext->set_draw_scale( 32 );
        use_tiles = true;
        panel_manager::get_manager().init();
        test_mode = false;
        ui = g->create_or_get_main_ui_adaptor();
        counter = make_shared_fast<game::draw_callback_t>( [this]() {
            ++redraws;
        } );
        g->add_draw_callback( counter );
        present();
        REQUIRE( redraws > 0 );
        redraws = 0;
    }

    static void present() {
        ui_manager::redraw();
        refresh_display();
    }

    static std::vector<uint32_t> pixels( const tripoint_bub_ms &where ) {
        const point p = tilecontext->player_to_screen( where.xy() );
        return renderer_test::read_display_pixels( { p.x, p.y, tilecontext->get_tile_width(),
                tilecontext->get_tile_height() } );
    }
};

void queue_pause()
{
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = SDL_GetWindowID( get_sdl_window() );
    event.key.scancode = SDL_SCANCODE_PERIOD;
    event.key.key = SDLK_PERIOD;
    event.key.down = true;
    REQUIRE( SDL_PushEvent( &event ) );
}

const tripoint_bub_ms field_center( 65, 65, 0 );

void prepare_field()
{
    clear_map_without_vision();
    clear_avatar();
    set_time_to_day();
    get_avatar().setpos( get_map(), field_center );
    lab_refresh();
}
} // namespace

void play_npc_tiles_turns( int count, const std::function<void()> &after )
{
    hit_display display;
    const auto start = get_avatar().pos_abs();
    for( int i = 0; i < count; ++i ) {
        CAPTURE( i );
        const auto before = calendar::turn;
        const int draws = display.redraws;
        REQUIRE( get_avatar().get_moves() > 0 );
        queue_pause();
        REQUIRE_FALSE( g->do_turn() );
        hit_display::present();
        REQUIRE( calendar::turn == before + 1_turns );
        REQUIRE( get_avatar().pos_abs() == start );
        REQUIRE( display.redraws > draws );
        if( after ) {
            after();
        }
    }
}

void play_npc_tiles_route( const std::function<char()> &next_input,
                           const std::function<void( char )> &after )
{
    hit_display display;
    for( int i = 0; i < 140; ++i ) {
        const char key = get_avatar().get_moves() > 0 ? next_input() : '-';
        if( !key ) {
            return;
        }
        CAPTURE( i, key, get_avatar().pos_abs() );
        const int moves = get_avatar().get_moves();
        bool waited = false;
        auto finish = make_shared_fast<game::draw_callback_t>( [&]() {
            if( !waited && get_avatar().get_moves() > 0 && get_avatar().get_moves() < moves ) {
                queue_pause();
                waited = true;
            }
        } );
        if( key != '-' ) {
            if( key != '.' ) {
                SDL_Event arrow{};
                arrow.type = SDL_EVENT_KEY_DOWN;
                arrow.key.windowID = SDL_GetWindowID( get_sdl_window() );
                switch( key ) {
                    case 'E': arrow.key.scancode = SDL_SCANCODE_RIGHT; break;
                    case 'W': arrow.key.scancode = SDL_SCANCODE_LEFT; break;
                    case 'S': arrow.key.scancode = SDL_SCANCODE_DOWN; break;
                    case 'N': arrow.key.scancode = SDL_SCANCODE_UP; break;
                    case '1': arrow.key.scancode = SDL_SCANCODE_1; break;
                    case '3': arrow.key.scancode = SDL_SCANCODE_3; break;
                    case '7': arrow.key.scancode = SDL_SCANCODE_7; break;
                    case '9': arrow.key.scancode = SDL_SCANCODE_9; break;
                    default: FAIL( "Unknown player key" );
                }
                arrow.key.key = SDL_GetKeyFromScancode( arrow.key.scancode, SDL_KMOD_NONE, false );
                arrow.key.down = true;
                REQUIRE( SDL_PushEvent( &arrow ) );
                g->add_draw_callback( finish );
            } else {
                queue_pause();
            }
        }
        const auto before = calendar::turn;
        const int draws = display.redraws;
        REQUIRE_FALSE( g->do_turn() );
        finish.reset();
        SDL_FlushEvent( SDL_EVENT_KEY_DOWN );
        hit_display::present();
        REQUIRE( calendar::turn == before + 1_turns );
        REQUIRE( display.redraws > draws );
        after( key );
    }
    FAIL( "The player route never finished" );
}

TEST_CASE( "Tiles hit feedback and queued input", "[tiles][npc_hit_check]" )
{
    prepare_field();
    const tripoint_bub_ms target = field_center + point::east * 3;
    npc &victim = spawn_npc( target.xy(), "test_talker" );
    lab_prepare( victim, faction_hells_raiders, itype_knife_large );
    victim.setpos( get_map(), target );
    lab_refresh();
    const bodypart_id torso( "torso" );
    const damage_instance damage( damage_pure, 1 );
    override_option delay( "ANIMATION_DELAY", "10" );
    hit_display display;
    REQUIRE( get_player_view().sees( get_map(), target ) );
    REQUIRE( g->is_in_viewport( target ) );
    input_context keys = get_default_mode_input_context();
    std::vector<drawn_sprite_record> sprites;
    renderer_test::log_draw_light( *tilecontext, &sprites );
    on_out_of_scope stop_log( [] { renderer_test::log_draw_light( *tilecontext, nullptr ); } );
    const auto draws = [&]( const std::string & id ) {
        return std::count_if( sprites.begin(), sprites.end(), [&]( const drawn_sprite_record & sprite ) {
            return sprite.id == id;
        } );
    };

    // Drain fixture startup events and finish the first input redraw.
    queue_pause();
    REQUIRE( keys.handle_input( 5 ) == "pause" );
    display.redraws = 0;
    sprites.clear();

    SECTION( "a hit invalidates the map without taking the next command" ) {
        const auto initial = hit_display::pixels( target );
        REQUIRE_FALSE( initial.empty() );
        queue_pause();
        REQUIRE( victim.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        CHECK( display.redraws == 0 );
        ui_manager::redraw_invalidated();
        refresh_display();
        CHECK( display.redraws == 1 );
        CHECK( draws( "animation_hit" ) == 1 );
        CHECK( hit_display::pixels( target ) != initial );
        CHECK( keys.handle_input( 5 ) == "pause" );
    }

    SECTION( "an impact below the view is visible through an opening only" ) {
        map &here = get_map();
        const tripoint_bub_ms above = target + tripoint::above;
        const ter_id original = here.ter( above );
        on_out_of_scope restore_floor( [&] { here.ter_set( above, original ); } );
        restore_on_out_of_scope<tripoint_rel_ms> offset( get_avatar().view_offset );
        get_avatar().view_offset.z() = 1;
        here.ter_set( above, ter_t_open_air );
        REQUIRE( victim.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        hit_display::present();
        REQUIRE_FALSE( here.dont_draw_lower_floor( above ) );
        CHECK( draws( "animation_hit" ) == 1 );

        sprites.clear();
        here.ter_set( above, ter_t_floor );
        REQUIRE( victim.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        hit_display::present();
        REQUIRE( here.dont_draw_lower_floor( above ) );
        CHECK( draws( "animation_hit" ) == 0 );
    }

    SECTION( "slow turns still show separate impacts after movement and death" ) {
        const tripoint_bub_ms moved = target + point::east;
        const tripoint_bub_ms last = field_center + point::west * 3;
        npc &other = spawn_npc( last.xy(), "test_talker" );
        lab_prepare( other, faction_hells_raiders, itype_knife_large );
        other.setpos( get_map(), last );
        lab_refresh();
        const character_id id = other.getID();

        REQUIRE( victim.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        victim.setpos( get_map(), moved );
        other.set_part_hp_cur( torso, 2 );
        REQUIRE( other.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        REQUIRE( other.deal_damage( nullptr, torso, damage ).total_damage() == 1 );
        other.check_dead_state( &get_map() );
        g->cleanup_dead();
        REQUIRE_FALSE( g->find_npc( id ) );
        CHECK( display.redraws == 0 );

        // Wait longer than the flash lifetime before the first possible frame.
        std::this_thread::sleep_for( std::chrono::milliseconds( 60 ) );
        CHECK_FALSE( tilecontext->expire_hit_animations() );
        hit_display::present();
        CHECK( display.redraws == 1 );
        CHECK( draws( "animation_hit" ) == 2 );
        const auto first = hit_display::pixels( target );
        const auto second = hit_display::pixels( last );
        const auto current = hit_display::pixels( moved );
        {
            display_buffer_draw_scope scope;
            REQUIRE( scope.should_draw() );
            std::multimap<point, formatted_text> labels;
            tilecontext->draw_hit_frame( field_center, labels );
            REQUIRE( labels.size() == 1 );
            CHECK( labels.begin()->second.text == "×2" );
        }

        std::this_thread::sleep_for( std::chrono::milliseconds( 60 ) );
        CHECK( tilecontext->expire_hit_animations() );
        CHECK_FALSE( tilecontext->expire_hit_animations() );
        sprites.clear();
        hit_display::present();
        CHECK( draws( "animation_hit" ) == 0 );
        CHECK( hit_display::pixels( target ) != first );
        CHECK( hit_display::pixels( last ) != second );
        CHECK( hit_display::pixels( moved ) == current );
    }

    SECTION( "no flash for zero damage or when the map cannot be shown" ) {
        CHECK( victim.deal_damage( nullptr, torso, damage_instance() ).total_damage() == 0 );
        get_avatar().add_effect( effect_sleep, 1_hours );
        REQUIRE( get_avatar().activity_limits_rendering() );
        g->draw_hit_player( victim, 1 );
        get_avatar().remove_effect( effect_sleep );
        hit_display::present();
        CHECK( draws( "animation_hit" ) == 0 );
    }

    SECTION( "avatar and projectile waits still suppress input after one draw" ) {
        queue_pause();
        g->draw_hit_player( get_avatar(), 1 );
        CHECK( display.redraws == 1 );
        CHECK( draws( "animation_hit" ) == 1 );
        CHECK( keys.handle_input( 5 ) == "TIMEOUT" );
        display.redraws = 0;
        queue_pause();
        g->draw_bullet( target, 0, {}, '*' );
        CHECK( display.redraws == 1 );
        CHECK( draws( "animation_bullet_normal" ) == 1 );
        CHECK( keys.handle_input( 5 ) == "TIMEOUT" );
    }

    SECTION( "zero animation delay does not consume input" ) {
        override_option no_wait( "ANIMATION_DELAY", "0" );
        queue_pause();
        g->draw_bullet( target, 0, {}, '*' );
        CHECK( display.redraws == 1 );
        CHECK( keys.handle_input( 5 ) == "pause" );
    }

    SECTION( "target practice shows each frame immediately and keeps input" ) {
        restore_on_out_of_scope<player_activity> restore( get_avatar().activity );
        get_avatar().activity = player_activity( target_practice_activity_actor() );
        queue_pause();
        g->draw_bullet( target, 0, {}, '*' );
        CHECK( display.redraws == 1 );
        CHECK( draws( "animation_bullet_normal" ) == 1 );
        g->draw_hit_player( victim, 1 );
        CHECK( display.redraws == 2 );
        CHECK( draws( "animation_hit" ) == 1 );
        CHECK( keys.handle_input( 5 ) == "pause" );
    }
}

// Exercise the real targeting window. Cancel after its first redraw so each
// comparison starts with the same aim, weapon, ammunition and target.
TEST_CASE( "Tiles aiming distinguishes the two sides of a low barrier", "[.][npc_aim_tiles]" )
{
    prepare_field();
    avatar &player = get_avatar();
    map &here = get_map();
    const auto target = field_center + point::east * 10;
    npc &victim = spawn_npc( target.xy(), "test_talker" );
    lab_prepare( victim, faction_hells_raiders, itype_knife_large );
    victim.setpos( here, target );
    victim.set_attitude( NPCATT_KILL );
    arm_shooter( player, itype_id( "usp_9mm" ) );
    player.recoil = 240;
    player.set_moves( 100 );
    lab_refresh();
    override_option display_numbers( "ACCURACY_DISPLAY", "numbers" );
    hit_display display;
    input_context keys = get_default_mode_input_context();
    queue_pause();
    REQUIRE( keys.handle_input( 5 ) == "pause" );
    const int ammo = player.get_wielded_item()->ammo_remaining();
    // The 120 x 40 software fixture uses the default wide targeting panel.
    // Isolate the confidence rows, away from the terrain and target description.
    const SDL_Rect odds{ fontwidth * ( TERMX - 32 ), 15 * fontheight, 30 * fontwidth, 7 * fontheight };
    const auto preview = [&]( int edge ) {
        here.furn_set( field_center + point::east, furn_str_id::NULL_ID() );
        here.furn_set( target + point::west, furn_str_id::NULL_ID() );
        if( edge != 0 ) {
            here.furn_set( field_center + point::east * edge, furn_str_id( "f_sandbag_half" ) );
        }
        lab_refresh();
        REQUIRE( player.sees( here, victim ) );
        aim_activity_actor aim = aim_activity_actor::use_wielded();
        SDL_Event cancel{};
        cancel.type = SDL_EVENT_KEY_DOWN;
        cancel.key.windowID = SDL_GetWindowID( get_sdl_window() );
        cancel.key.scancode = SDL_SCANCODE_ESCAPE;
        cancel.key.key = SDLK_ESCAPE;
        cancel.key.down = true;
        REQUIRE( SDL_PushEvent( &cancel ) );
        REQUIRE( target_handler::mode_fire( player, aim ).empty() );
        REQUIRE( aim.aborted );
        CHECK( player.get_wielded_item()->ammo_remaining() == ammo );
        CHECK( player.recoil == 240 );
        return renderer_test::read_display_pixels( odds );
    };
    const auto open = preview( 0 );
    CHECK( ( preview( 1 ) == open ) );
    CHECK( ( preview( 9 ) != open ) );
    CHECK( ( preview( 0 ) == open ) );
}

TEST_CASE( "Tiles throw confidence distinguishes breakable glass from a fence",
           "[.][projectile_aim_tiles]" )
{
    prepare_field();
    avatar &player = get_avatar();
    map &here = get_map();
    const auto target = field_center + point::east * 4;
    const auto edge = target + point::west;
    npc &victim = spawn_npc( target.xy(), "test_talker" );
    lab_prepare( victim, faction_hells_raiders, itype_knife_large );
    victim.setpos( here, target );
    victim.set_attitude( NPCATT_KILL );
    player.set_skill_level( skill_id( "throw" ), 10 );
    player.set_moves( 100 );
    player.set_wielded_item( item( itype_id( "rock" ) ) );
    REQUIRE( player.throw_range( *player.get_wielded_item() ) >= 4 );
    lab_refresh();
    override_option display_numbers( "ACCURACY_DISPLAY", "numbers" );
    hit_display display;
    input_context keys = get_default_mode_input_context();
    queue_pause();
    REQUIRE( keys.handle_input( 5 ) == "pause" );
    // The throw panel omits the gun and recoil rows. Read only the odds
    // from the software renderer, away from the tile on the map.
    const SDL_Rect odds{ fontwidth * ( TERMX - 32 ), 10 * fontheight, 30 * fontwidth, 7 * fontheight };
    const auto throw_rock = [&]( const ter_str_id & tile, bool confirm ) {
        here.ter_set( edge, tile );
        lab_refresh();
        REQUIRE( player.sees( here, victim ) );
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.windowID = SDL_GetWindowID( get_sdl_window() );
        key.key.scancode = confirm ? SDL_SCANCODE_RETURN : SDL_SCANCODE_ESCAPE;
        key.key.key = confirm ? SDLK_RETURN : SDLK_ESCAPE;
        key.key.down = true;
        REQUIRE( SDL_PushEvent( &key ) );
        avatar_action::plthrow_wielded( player );
    };
    const auto preview = [&]( const ter_str_id & tile ) {
        throw_rock( tile, false );
        REQUIRE( player.get_wielded_item() );
        CHECK( player.get_wielded_item()->typeId() == itype_id( "rock" ) );
        CHECK( player.get_moves() == 100 );
        CHECK( here.ter( edge ) == tile );
        return renderer_test::read_display_pixels( odds );
    };
    const auto open = preview( ter_t_floor );
    CHECK( ( preview( ter_str_id( "t_window" ) ) == open ) );
    const auto blocked = preview( ter_str_id( "t_chainfence" ) );
    CHECK( ( blocked != open ) );
    CHECK( ( preview( ter_str_id( "t_reinforced_glass" ) ) == blocked ) );
    CHECK( ( preview( ter_t_floor ) == open ) );

    REQUIRE( victim.guaranteed_hostile() );
    const int hp = victim.get_hp();
    restore_on_out_of_scope<cata_default_random_engine> restore( rng_get_engine() );
    rng_set_engine_seed( 17 );
    throw_rock( ter_str_id( "t_window" ), true );
    CHECK_FALSE( player.get_wielded_item() );
    CHECK( here.ter( edge ) == ter_str_id( "t_window_frame" ) );
    CHECK( victim.get_hp() < hp );
}

// Manual replay. Keep the same test and options when comparing rendering revisions.
// The dummy SDL driver measures software rendering, never compositor or keyboard latency.
TEST_CASE( "replay visible character impacts in Tiles", "[.][npc_hit_replay]" )
{
    const char *layout = std::getenv( "CAOL_HIT_REPLAY" );
    REQUIRE( layout );
    const std::string scene( layout );
    const bool mixed = scene == "mixed" || scene == "mixed8";
    const bool quiet = scene == "quiet";
    const bool projectile = scene == "projectile";
    const bool burst = scene == "burst";
    REQUIRE( ( mixed || quiet || projectile || burst || scene == "single" ) );
    const int count = scene == "mixed8" || burst ? 8 : mixed || quiet ? 32 : projectile ? 2 : 1;
    const int frames = mixed ? 12 : 120;
    const bool audit = std::getenv( "CAOL_TURN_AUDIT" ) != nullptr;
    override_option autosave( "AUTOSAVE", "false" );
    override_option llm( "LLM_INTENT_ENABLE", "false" );
    scoped_weather_override sunny( weather_sunny );
    if( mixed ) {
        const std::string world = world_generator->active_world->world_name;
        REQUIRE( g->save() );
        REQUIRE( turn_handler::cleanup_at_end() );
        world_generator->set_active_world( nullptr );
        REQUIRE( g->load( world ) );
    }
    g->set_safe_mode( SAFE_MODE_OFF );
    prepare_field();
    avatar &player = get_avatar();
    if( mixed && g->new_game ) {
        player.pause();
        REQUIRE_FALSE( g->do_turn() );
    }
    rng_set_engine_seed( Catch::rngSeed() );
    std::vector<npc *> actors;
    for( int i = 0; i < count; ++i ) {
        const point axis = i % 4 == 0 ? point::east : i % 4 == 1 ? point::west :
                           i % 4 == 2 ? point::north : point::south;
        const tripoint_bub_ms p = field_center + axis * 10 + point( axis.y,
                                  axis.x ) * ( count == 1 ? 0 : 2 * ( i / 4 ) - 7 );
        npc &actor = spawn_npc( p.xy(), "test_talker" );
        lab_prepare( actor, quiet ? faction_your_followers : faction_hells_raiders,
                     itype_knife_large );
        actor.setpos( get_map(), p );
        actor.set_attitude( quiet ? NPCATT_NULL : NPCATT_KILL );
        if( mixed ) {
            spawn_test_monster( "mon_zombie", p + axis * 3 );
            spawn_test_monster( "mon_zombie", p + axis * 5 );
        } else {
            actors.push_back( &actor );
        }
    }
    lab_refresh();
    hit_display display;
    REQUIRE( get_player_view().sees( get_map(), field_center + point::east * 10 ) );
    REQUIRE( g->is_in_viewport( field_center + point::east * 10 ) );
    input_context keys = get_default_mode_input_context();
    queue_pause();
    REQUIRE( keys.handle_input( 5 ) == "pause" );
    hit_display::present();
    display.redraws = 0;
    std::vector<std::chrono::microseconds::rep> samples;
    std::vector<std::chrono::microseconds::rep> input;
    std::vector<std::chrono::microseconds::rep> accepted_at;
    accepted_at.reserve( frames );
    samples.reserve( frames );
    input.reserve( frames );
    const bodypart_id torso( "torso" );
    const damage_instance damage( damage_pure, 1 );
    std::cerr << "REPLAY_BEGIN " << scene << " " << SDL_GetCurrentVideoDriver() << " "
              << SDL_GetRendererName( get_sdl_renderer().get() ) << '\n';
    for( int i = 0; i < frames; ++i ) {
        const clock_type::time_point start = clock_type::now();
        queue_pause();
        const std::string action = keys.handle_input( 5 );
        const clock_type::time_point accepted = clock_type::now();
        REQUIRE( action == "pause" );
        if( mixed ) {
            if( player.get_moves() > 0 ) {
                player.pause();
            }
            REQUIRE_FALSE( g->do_turn() );
        } else if( !quiet ) {
            for( npc *actor : actors ) {
                if( projectile ) {
                    g->draw_bullet( actor->pos_bub() + point::south, 0, {}, '*' );
                }
                actor->set_part_hp_cur( torso, actor->get_part_hp_max( torso ) );
                REQUIRE( actor->deal_damage( nullptr, torso, damage ).total_damage() == 1 );
            }
        }
        hit_display::present();
        const clock_type::time_point end = clock_type::now();
        samples.push_back( std::chrono::duration_cast<std::chrono::microseconds>
                           ( end - accepted ).count() );
        accepted_at.push_back( std::chrono::duration_cast<std::chrono::microseconds>(
                                   accepted.time_since_epoch() ).count() );
        input.push_back( std::chrono::duration_cast<std::chrono::microseconds>
                         ( accepted - start ).count() );
        if( audit ) {
            const auto state = []( const Creature & who ) {
                std::cout << ' ' << who.pos_bub() << '/' << who.get_moves() << '/' << who.get_hp();
            };
            std::cout << "HIT_STATE " << i << ' ' << rng_get_engine();
            state( player );
            for( const npc &who : g->all_npcs() ) {
                std::cout << " N" << who.getID().get_value();
                state( who );
            }
            for( const monster &who : g->all_monsters() ) {
                std::cout << " M";
                state( who );
            }
            std::cout << '\n';
        }
    }
    std::cerr << "REPLAY_END " << scene << " draws=" << display.redraws << '\n';
    for( int i = 0; i < frames; ++i ) {
        std::cout << "HIT_US " << input[i] << " " << samples[i] << " " << accepted_at[i] << '\n';
    }
}

#endif
