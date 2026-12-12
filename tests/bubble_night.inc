// Included after mixed_faction_journey_test.cpp. Run against disposable McWilliams.
#include <array>
#include <tuple>

namespace
{
namespace bubble_night
{
using namespace bandit_live_world;
using phase = hostile_operation_phase;
const efftype_id flee_player( "npc_flee_player" );
const efftype_id run_away( "npc_run_away" );

struct sample {
    int turn = 0;
    tripoint_abs_ms player;
    tripoint_abs_ms pos;
    tripoint_abs_omt goal;
    std::vector<tripoint_abs_omt> path;
    int mission = 0;
    int hp = 0;
    int persistent = 0;
    int local = 0;
    bool active = false;
    bool inside = false;
    bool dead = false;
    bool fighting = false;
    bool fleeing = false;
    bool withdrawing = false;
    bool resolved = false;
    member_state state = member_state::missing;
    phase stage = phase::assembling;
    simulation_owner owner = simulation_owner::abstract;
    int epoch = 0;
    int advanced = -1;
    int waypoint = -1;
    int reached = -1;
    int sweep = 0;
    std::int64_t work = 0;
    std::int64_t serviced = -1;
    std::string outcome;

    auto durable() const {
        return std::tie( turn, player, pos, goal, path, mission, hp, active, dead, state, stage,
                         owner, epoch, advanced, waypoint, reached, sweep, work, serviced, outcome,
                         withdrawing, resolved );
    }

    auto transition() const {
        return std::tie( active, dead, fighting, fleeing, withdrawing, resolved, state, stage,
                         owner, epoch, mission, goal, sweep, outcome );
    }
};

std::ostream &operator<<( std::ostream &out, const sample &s )
{
    return out << "t=" << s.turn << " player=" << s.player << " ms=" << s.pos
           << " owner=" << ( s.dead ? "dead" : s.active ? "local" : "overmap" )
           << " copies=" << s.persistent << "/" << s.local << " in=" << s.inside
           << " duty=" << to_string( s.state ) << "/" << to_string( s.owner ) << "#" << s.epoch
           << " phase=" << to_string( s.stage ) << " job=" << s.mission << " goal=" << s.goal
           << " path=" << s.path.size() << " wp=" << s.waypoint << "/" << s.reached
           << " work=" << s.work << "@" << s.serviced
           << " cursor=" << s.advanced << " sweep=" << s.sweep << "/" << s.outcome
           << " hp=" << s.hp << " combat=" << s.fighting << " flee=" << s.fleeing
           << " withdraw=" << s.withdrawing;
}

struct raider {
    explicit raider( int number ) : id( number ) {}
    character_id id;
    shared_ptr_fast<npc> body;
    sample before;
    sample now;
    bool travelled = false;
    bool entered = false;
    bool walked_out = false;
    bool walked_back = false;
    bool approached = false;
    bool local_step = false;
    bool contacted = false;
    bool withdrew = false;
    bool exited = false;
    bool homeward_step = false;
    bool home = false;
    bool killed = false;
    int last_motion = 0;
};

struct journey {
    explicit journey( int selected ) : number( selected ) {}
    const int number;
    std::array<raider, 2> guards{ raider( 8 ), raider( 9 ) };
    std::string source;
    std::string activity;
    int generation = 0;
    tripoint_abs_ms start;
    tripoint_abs_omt anchor;
    tripoint_abs_omt rally;
    tripoint_abs_omt target;
    std::vector<tripoint_abs_omt> route;
    bool walking = false;
    bool reversing = false;
    bool returned = false;
    bool released = false;
    int steps = 0;
    int reloads = 0;
    bool reported = false;

    void log( const raider &r, const char *event ) const {
        std::cout << "\nBUBBLE_STEP case=" << number << " event=" << event << " id=" << r.id.get_value()
                  << " op=" << activity << "#" << generation << " target=" << target
                  << " rally=" << rally << " home=" << anchor << " before " << r.before
                  << " after " << r.now << std::endl;
    }

    void check( bool ok, const char *reason ) {
        if( !ok ) {
            reported = true;
            for( const raider &r : guards ) {
                log( r, reason );
            }
            INFO( reason );
            CAPTURE( number, source, generation, steps, reloads );
            REQUIRE( ok );
        }
    }

    // find_npc alone returns the first persistent match, even for an active NPC.
    void read( raider &r, const site_record &site ) {
        const auto &op = site.active_hostile_operation;
        const auto &job = op.reservation;
        r.before = std::move( r.now );
        r.now = {};
        auto &s = r.now;
        s.turn = to_turn<int>( calendar::turn );
        s.player = get_avatar().pos_abs();
        s.stage = op.phase;
        s.owner = job.owner;
        s.epoch = job.handoff_epoch;
        s.advanced = job.last_advanced_minutes;
        s.waypoint = job.waypoint_index;
        s.reached = job.actor_route_waypoint;
        s.sweep = op.sweep.cursor;
        s.outcome = op.sweep_outcome;
        s.withdrawing = std::find( op.withdrawing_member_ids.begin(), op.withdrawing_member_ids.end(),
                                   r.id ) != op.withdrawing_member_ids.end();
        s.resolved = job.member_is_resolved( r.id );
        const auto work = job.coarse_member_work.find( r.id );
        if( work != job.coarse_member_work.end() ) {
            s.work = work->second.work_millis;
            s.serviced = work->second.serviced_active_turns;
        }
        const auto *record = site.find_member( r.id );
        if( record ) {
            s.state = record->state;
        }
        const auto body = overmap_buffer.find_npc( r.id );
        overmap_buffer.foreach_npc( [&]( npc & candidate ) {
            s.persistent += candidate.getID() == r.id;
        } );
        const auto local = g->get_npcs_if( [&]( const npc & candidate ) {
            return candidate.getID() == r.id;
        } );
        s.local = static_cast<int>( local.size() );
        // Retain the last real body long enough to witness cleanup on a death turn.
        const auto &actor = body ? body : r.body;
        if( actor ) {
            s.pos = actor->pos_abs();
            s.inside = get_map().inbounds( s.pos );
            s.active = actor->is_active();
            s.dead = actor->is_dead();
            s.hp = actor->hp_percentage();
            s.goal = actor->goal;
            s.path = actor->omt_path;
            s.mission = static_cast<int>( actor->mission );
            s.fighting = s.active && actor->current_target() && actor->get_attitude() == NPCATT_KILL;
            s.fleeing = actor->get_attitude() == NPCATT_FLEE || actor->get_attitude() == NPCATT_FLEE_TEMP ||
                        actor->has_effect( flee_player ) || actor->has_effect( run_away );
        }
        check( record && record->npc_id == r.id, "lost-roster-member" );
        check( !body || !r.body || body == r.body, "identity-replaced" );
        check( s.persistent == ( body ? 1 : 0 ), "persistent-count" );
        check( s.local == ( s.active ? 1 : 0 ) && ( local.empty() || local.front() == body.get() ),
               "local-count-or-body" );
        if( body ) {
            r.body = body;
        }
        if( s.dead ) {
            check( !r.home && !s.active, "dead-still-active" );
            return;
        }
        check( body && !r.killed && body->getID() == r.id, "missing-or-revived" );
        const auto *bucket = overmap_buffer.find_loaded_overmap( project_to<coords::om>(
                                 body->pos_abs_omt().xy() ) );
        check( bucket && bucket->find_npc( r.id ) == body, "wrong-overmap" );
        check( s.active == s.inside, "partial-handoff" );
        const auto &lease = body->get_bandit_live_world_projection_lease();
        check( lease.present == ( !released && !s.resolved && s.owner == simulation_owner::local ),
               "projection-ownership" );
        if( lease.present ) {
            check( lease.site_id == source && lease.activity_id == activity && lease.owner == "local" &&
                   lease.generation == generation && lease.handoff_epoch == s.epoch &&
                   lease.last_advanced_minutes == s.advanced, "projection-cursor" );
        }
    }

    void follow( raider &r, const site_record &site ) {
        const auto &job = site.active_hostile_operation.reservation;
        const auto &s = r.now;
        const auto &p = r.before;
        const auto *duty = active_operation_duty_site_for( overmap_buffer.global_state.bandit_live_world,
                           r.id );
        if( !p.turn || s.transition() != p.transition() || s.path.size() != p.path.size() ||
            project_to<coords::omt>( p.pos ) != project_to<coords::omt>( s.pos ) ) {
            log( r, released ? "release" : "change" );
        }
        if( s.dead ) {
            const bool casualty = std::count( job.casualty_ids.begin(), job.casualty_ids.end(), r.id ) == 1;
            const bool confirmed = s.state == member_state::dead && !duty &&
                                   ( released || ( casualty && s.resolved ) );
            check( confirmed || ( !released && !r.killed && !s.resolved ), "unconfirmed-death" );
            if( confirmed && !r.killed ) {
                log( r, "confirmed-death" );
            }
            r.killed = confirmed;
            return;
        }
        check( s.state != member_state::dead && s.state != member_state::missing &&
               s.state != member_state::orphaned, "lost-living-member" );
        const auto omt = project_to<coords::omt>( s.pos );
        if( p.turn == s.turn && p.player != s.player ) {
            check( p.pos == s.pos, "map-shift-moved-raider" );
        }
        if( p.turn && p.pos != s.pos ) {
            r.travelled = true;
            if( s.turn > p.turn && p.active && s.active && p.stage == phase::approaching ) {
                r.local_step = true;
            }
            if( r.exited && !p.active && !s.active ) {
                r.homeward_step = true;
            }
            if( s.stage == phase::approaching && omt != rally && p.stage == phase::approaching ) {
                r.approached = true;
            }
        }
        if( !p.turn || p.pos != s.pos || p.stage != s.stage || s.fighting || s.fleeing ) {
            r.last_motion = s.turn;
        }
        if( !p.active && s.active && p.turn ) {
            r.entered = true;
        }
        if( s.stage == phase::committed_contact && !r.contacted ) {
            check( r.approached && r.local_step && s.active && omt == route.back() &&
                   s.state == member_state::local_contact, "contact-without-arrival" );
            r.contacted = true;
        }
        if( s.withdrawing || s.stage == phase::returning_home ) {
            r.withdrew = true;
        }
        if( r.withdrew && p.active && !s.active ) {
            r.exited = true;
        }
        if( s.resolved || released ) {
            check( r.contacted && r.homeward_step && omt == anchor && !s.active &&
                   s.state == member_state::at_home && !duty, "release-away-from-home" );
            r.home = true;
            return;
        }
        check( !r.home && duty == &site, "duty-gap" );
        if( s.stage == phase::approaching || s.stage == phase::returning_home ) {
            const auto destination = s.stage == phase::approaching ? route.back() : anchor;
            if( !s.active && omt != destination && !s.fighting && !s.fleeing ) {
                check( s.goal == destination && s.mission == NPC_MISSION_TRAVELLING &&
                       ( s.path.empty() || s.path.front() == destination ), "lost-travel-order" );
            }
            check( omt == destination ||
                   s.turn - r.last_motion <= 4 * to_turns<int>( time_between_npc_OM_moves ),
                   "travel-stall" );
        }
    }

    void observe( bool loaded = false ) {
        const auto *site = overmap_buffer.global_state.bandit_live_world.find_site( source );
        check( site != nullptr, "missing-site" );
        const auto &op = site->active_hostile_operation;
        const auto &job = op.reservation;
        if( !generation ) {
            start = get_avatar().pos_abs();
            anchor = site->anchor;
            rally = op.rally_omt;
            target = job.target_omt;
            route = job.shared_route;
            activity = job.activity_id;
            generation = job.generation;
        }
        released = site->applied_return_generation == generation;
        for( auto &r : guards ) {
            read( r, *site );
        }
        check( walking || get_avatar().pos_abs() == start, "uncommanded-displacement" );
        if( released ) {
            check( !op.is_active(), "released-but-reserved" );
        } else {
            check( op.is_active() && op.operation_kind == hostile_operation_kind::raid &&
                   job.activity_id == activity && job.generation == generation && job.camp_id == source &&
                   job.member_ids.size() == 2 && job.member_ids.front() == guards[0].id &&
                   job.member_ids.back() == guards[1].id, "raid-replaced" );
            check( !route.empty() && job.shared_route == route && job.target_omt == target &&
                   op.rally_omt == rally && site->anchor == anchor, "raid-retargeted" );
            const auto &p = guards.front().before;
            if( p.turn ) {
                check( is_valid_hostile_operation_phase_transition( p.stage, op.phase ), "phase-reset" );
                check( job.handoff_epoch == p.epoch + ( job.owner != p.owner ) &&
                       job.last_advanced_minutes >= p.advanced, "cursor-discontinuity" );
            }
            check( !job.local_projection_reconciliation_rejected, "projection-rejected" );
            if( op.phase != phase::lost ) {
                check( ( job.owner == simulation_owner::local ) == ( op.phase == phase::committed_contact ),
                       "phase-owner" );
            }
        }
        for( auto &r : guards ) {
            if( loaded ) {
                log( r, "loaded" );
                check( r.now.durable() == r.before.durable(), "reload-discontinuity" );
            }
            follow( r, *site );
        }
        check( guards[0].now.dead || guards[1].now.dead || guards[0].now.pos != guards[1].now.pos,
               "stacked-members" );
    }

    // Use the fixture's northward route while the raiders wait for night. Both
    // must actually leave local simulation, then re-enter on the reverse walk.
    void walk( bool paid ) {
        if( !( number & 1 ) || returned ) {
            return;
        }
        avatar &u = get_avatar();
        if( !walking ) {
            if( !paid || is_night( calendar::turn ) ) {
                return;
            }
            for( const auto &r : guards ) {
                if( !r.travelled || !r.entered || !r.now.active || r.now.stage != phase::rallying ||
                    project_to<coords::omt>( r.now.pos ) != rally ) {
                    return;
                }
            }
            walking = true;
            g->set_safe_mode( SAFE_MODE_OFF );
        }
        if( !reversing && guards[0].walked_out && guards[1].walked_out ) {
            reversing = true;
        }
        if( reversing && u.pos_abs() == start ) {
            check( guards[0].walked_back && guards[1].walked_back, "no-recross" );
            returned = true;
            walking = false;
            return;
        }
        if( u.get_moves() <= 0 ) {
            return;
        }
        const tripoint_abs_ms dest = reversing ? start : tripoint_abs_ms( 3396, 937, 0 );
        map &here = get_map();
        check( ++steps <= 240 && u.pos_abs() != dest, "walk-missed-boundary" );
        const auto plan = here.route( u, pathfinding_target::radius( here.get_bub( dest ), 0 ) );
        check( !plan.empty() && here.passable( plan.front() ) && g->is_empty( plan.front() ),
               "walk-obstructed" );
        const auto old = u.pos_abs();
        const auto origin = here.get_abs_sub();
        const auto next = here.get_abs( plan.front() );
        bool melee = false;
        const bool acted = avatar_action::move( u, here, next - old, &melee );
        observe();
        for( auto &r : guards ) {
            const auto &p = r.before;
            const auto &s = r.now;
            check( p.pos == s.pos && p.turn == s.turn, "walk-moved-raider" );
            if( p.active != s.active ) {
                check( here.get_abs_sub() != origin, "ownership-without-map-shift" );
                if( !reversing && !s.active ) {
                    r.walked_out = true;
                } else if( r.walked_out && reversing && s.active ) {
                    r.walked_back = true;
                }
            }
        }
        check( acted && !melee && ( u.pos_abs() == next || ( u.pos_abs() == old && u.get_moves() <= 0 ) ),
               "walk-failed" );
    }

    void reload() {
        for( auto &r : guards ) {
            log( r, "save" );
            r.body.reset();
        }
        check( g->save(), "save-failed" );
        check( turn_handler::cleanup_at_end(), "cleanup-failed" );
        world_generator->set_active_world( nullptr );
        check( g->load( "McWilliams" ), "load-failed" );
        observe( true );
        ++reloads;
    }

    void finish() {
        check( !( number & 1 ) || ( returned && steps > 0 ), "missing-walk" );
        for( const auto &r : guards ) {
            check( r.travelled && r.entered && r.approached, "no-night-progress" );
        }
        const bool persist = number & 2;
        if( persist ) {
            reload();
        }
        // Allow one full travel service per homeward edge plus approach,
        // search and detours. Never count ongoing combat or timeout as success.
        const int cadence = to_turns<int>( time_between_npc_OM_moves );
        const int limit = guards[0].now.turn + 28 * cadence;
        bool first = persist;
        const auto settled = [&]() {
            return released || ( guards[0].killed && guards[1].killed &&
                                 guards[0].now.stage == phase::lost );
        };
        while( !settled() && guards[0].now.turn < limit ) {
            const int prior = guards[0].now.turn;
            if( get_avatar().get_moves() > 0 ) {
                get_avatar().pause();
            }
            const bool ended = g->do_turn();
            observe();
            const auto &s = guards[0].now;
            check( !ended && ( s.turn == prior + 1 || ( first && s.turn == prior ) ), "turn-ended" );
            first = false;
            if( persist && reloads == 1 && s.stage == phase::committed_contact ) {
                reload();
                first = true;
            }
        }
        if( !settled() ) {
            for( const auto &r : guards ) {
                log( r, r.killed ? "death" : r.now.fighting ? "combat" :
                     r.now.withdrawing || r.now.fleeing ? "retreat" : "unsettled" );
            }
        }
        for( const auto &r : guards ) {
            check( r.contacted, r.killed ? "death-before-contact" : "no-contact" );
            check( ( released && r.home ) || r.killed,
                   r.now.fighting ? "combat-unresolved" : r.now.fleeing || r.now.withdrawing ?
                   "withdrawal-unresolved" : "raid-unresolved" );
            if( r.home ) {
                log( r, "survivor-home" );
            }
        }
        check( settled(), "raid-not-settled" );
        check( !persist || reloads == 2, "missing-contact-reload" );
    }
};

} // namespace bubble_night
} // namespace

TEST_CASE( "McWilliams night raiders cross the bubble and account for each member",
           "[.][saved_world_replay][bubble_night]" )
{
    const char *raw = std::getenv( "CAOL_BUBBLE_CASE" );
    const std::string value = raw ? raw : "0";
    CAPTURE( value );
    REQUIRE( value.size() == 1 );
    REQUIRE( ( value[0] >= '0' && value[0] <= '7' ) );
    const int number = value[0] - '0';
    bubble_night::journey run( number );
    const night_observer monitor = [&]( const std::string & site, bool paid, night_event event ) {
        if( !run.generation ) {
            run.source = site;
            run.observe();
        }
        if( event == night_event::departed ) {
            run.finish();
        } else if( event == night_event::input ) {
            run.walk( paid );
        } else {
            run.observe();
        }
    };
    try {
        mixed_journey( true, monitor );
    } catch( ... ) {
        if( run.generation && !run.reported ) {
            for( const auto &r : run.guards ) {
                run.log( r, "mixed-journey-failure" );
            }
        }
        throw;
    }
    std::cout << "\nBUBBLE_OK " << number << std::endl;
}
