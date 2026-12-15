#include "camp_board_model.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "camp_board.h"
#include "camp_radio.h"
#include "character_id.h"
#include "faction.h"
#include "game.h"
#include "game_constants.h"
#include "item.h"
#include "item_location.h"
#include "localized_comparator.h"
#include "map.h"
#include "npc.h"
#include "npctalk.h"
#include "npctalk_rules.h"
#include "output.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "simple_pathfinding.h"
#include "skill.h"
#include "string_formatter.h"
#include "talker.h"
#include "talker_npc.h"
#include "translations.h"
#include "uilist.h"

static const activity_id ACT_CAMP_PATROL( "ACT_CAMP_PATROL" );

namespace camp_board
{

static bool present( const basecamp &camp, const npc &person )
{
    return !person.has_companion_mission() &&
           ( camp.camp_omt_pos() == person.pos_abs_omt() || camp.point_within_camp( person.pos_abs_omt() ) );
}

static bool in_person( const npc &person )
{
    const avatar &you = get_avatar();
    return person.is_active() && !person.has_companion_mission() && !person.is_dead() &&
           person.posz() == you.posz() && rl_dist( person.pos_abs(), you.pos_abs() ) <= SEEX * 2 &&
           you.sees( get_map(), person.pos_bub() );
}

static bool can_order( const npc &person )
{
    const avatar &you = get_avatar();
    const npc_attitude attitude = person.get_attitude();
    return in_person( person ) && person.is_player_ally() && !person.is_hallucination() &&
           !person.in_sleep_state() && !you.is_mute() &&
           person.can_hear( you.pos_bub(), you.get_shout_volume() ) &&
           attitude != NPCATT_FLEE && attitude != NPCATT_FLEE_TEMP && attitude != NPCATT_KILL &&
           ( !person.get_faction() || !person.get_faction()->wont_talk_to_you() );
}

static bool idle_for_order( const npc &person )
{
    return !camp_radio::on_squad( person ) && !travelling( person ) &&
           !person.has_activity() && person.activity.is_null();
}

bool can_station( const basecamp &camp, const npc &person )
{
    return !camp.accessed_by_radio() && !person.assigned_camp && person.is_following() &&
           person.is_player_ally() && !person.is_hallucination() && idle_for_order( person ) &&
           in_person( person ) &&
           at_site( person.pos_abs_omt() ) == &camp && g->get_follower_list().count( person.getID() );
}

std::string status_of( const basecamp &camp, const npc &person )
{
    if( camp.radio_squad && camp.radio_squad->contains( person.getID() ) ) {
        return camp.radio_squad->returning ? _( "Squad • returning" ) :
               string_format( _( "Squad • %s" ), camp.radio_squad->destination.to_string() );
    }
    if( person.has_companion_mission() ) {
        return ready( person ) ? _( "Awaiting return" ) : _( "On a mission" );
    }
    if( travelling( person ) ) {
        return _( "Travelling" );
    }
    if( person.pos_abs_omt().is_invalid() ) {
        return _( "Location unknown" );
    }
    if( !present( camp, person ) ) {
        return person.is_following() ? _( "Following • away" ) : _( "Away" );
    }
    if( person.in_sleep_state() ) {
        return _( "Asleep" );
    }
    if( !person.activity.is_null() ) {
        return person.activity.get_verb().translated();
    }
    if( person.has_activity() ) {
        const player_activity &next = person.peek_destination_activity();
        return next.is_null() ? _( "Busy" ) :
               string_format( _( "En route • %s" ), next.get_verb().translated() );
    }
    if( person.has_camp_patrol_order() ) {
        return _( "On patrol" );
    }
    if( person.is_following() ) {
        return _( "Following" );
    }
    if( person.is_guarding() ) {
        return _( "Guarding" );
    }
    return person.is_active() ? _( "On site" ) : _( "On site • inactive" );
}

static std::string best_skill( const npc &person )
{
    const auto skills = Skill::get_skills_sorted_by( [&person]( const Skill & a, const Skill & b ) {
        const float left = person.get_skill_level( a.ident() );
        const float right = person.get_skill_level( b.ident() );
        return left == right ? localized_compare( a.name(), b.name() ) : left > right;
    } );
    for( const Skill *skill : skills ) {
        if( !skill->is_combat_skill() ) {
            return string_format( "%1$s %2$.2f", skill->name(), person.get_skill_level( skill->ident() ) );
        }
    }
    return _( "No skill information" );
}

static std::string sound_rule( const basecamp &camp, const npc &person )
{
    std::string info = person.rules.has_flag( ally_rule::ignore_noise ) ?
                       _( "Personal rule: ignore noise." ) : _( "Personal rule: investigate noise." );
    if( person.has_camp_patrol_order() ) {
        const camp_patrol_shift_cache_view cached = camp.get_cached_current_patrol_shift_plan();
        if( cached.freshness != camp_patrol_cache_freshness::current || !cached.plan ) {
            info += _( "  Current patrol override unverified." );
        } else if( person.job.get_priority_of_job( ACT_CAMP_PATROL ) > 0 &&
                   ( person.mission == NPC_MISSION_GUARD || person.mission == NPC_MISSION_GUARD_PATROL ) &&
                   describe_camp_patrol_guard_runtime( *cached.plan, person.getID(), calendar::turn ) ) {
            info += _( "  Patrol currently controls the sound rule." );
        }
    }
    return info;
}

void add_people_and_duties( content &view, basecamp &camp, const comp_list &posted )
{
    comp_list people = posted;
    if( view.station ) {
        for( const npc_ptr &person : follower_roster() ) {
            if( can_station( camp, *person ) ) {
                people.push_back( person );
            }
        }
    }
    for( const npc_ptr &ptr : people ) {
        const npc &person = *ptr;
        const bool stationed = person.assigned_camp == camp.camp_omt_pos();
        row item;
        item.run = command::person;
        item.person = person.getID();
        item.key = "person:" + std::to_string( item.person.get_value() );
        item.label = worker_name( person, people );
        item.group = stationed ? _( "Posted here" ) : _( "Available to station" );
        item.status = status_of( camp, person );
        item.can_give = !view.radio && can_order( person );
        item.secondary = best_skill( person );
        item.detail = item.group + "  ·  " + item.status + "\n" +
                      string_format( _( "Best practical skill: %s" ), item.secondary );
        if( stationed ) {
            view.staff.push_back( { item.person, item.label, item.status } );
            view.on_site += present( camp, person );
        }
        if( person.has_companion_mission() ) {
            const npc_companion_mission &job = person.get_companion_mission();
            if( job.position == camp.camp_omt_pos() && job.role_id == base_camps::id ) {
                item.detail += "\n" + task_name( camp, job.miss_id );
            }
        } else if( stationed && ( !person.activity.is_null() || person.has_activity() ) ) {
            // Local actors temporarily park their work while walking. Read it
            // in place, without resuming or replacing the destination.
            const bool walking = person.activity.is_null() && !person.peek_destination_activity().is_null();
            const player_activity &task = walking ? person.peek_destination_activity() : person.activity;
            row current;
            current.run = command::progress;
            current.person = item.person;
            current.key = "activity:" + item.key + ":" + task.id().str();
            current.label = item.label;
            current.group = task.is_null() ? _( "Busy" ) : task.get_verb().translated();
            current.status = walking ? _( "En route" ) : _( "Unknown" );
            current.detail = current.group;
            view.page( tab::overview ).push_back( std::move( current ) );
        }
        item.detail += "\n\n" + sound_rule( camp, person );
        if( view.radio ) {
            item.enabled = false;
            item.detail += "\n\n" + std::string( _( "Personal actions require an in-person visit." ) );
        } else if( !in_person( person ) ) {
            item.detail += "\n\n" + std::string( _( "Out of reach.  You can still inspect their record." ) );
        } else if( !item.can_give ) {
            item.detail += "\n\n" + std::string(
                               _( "Orders require a willing companion who can hear and respond." ) );
        } else {
            item.detail += "\n\n" + std::string( _( "Talk, give items, set orders or manage this post." ) );
        }
        view.page( tab::people ).push_back( std::move( item ) );
    }
    add_duties( view, camp, posted );
}

static npc_ptr find_person( const access &entry, character_id id )
{
    basecamp *camp = entry.resolve();
    npc_ptr person = overmap_buffer.find_npc( id );
    if( entry.radio || !camp || !person || person->is_dead() ||
        !g->get_follower_list().count( id ) ||
        ( person->assigned_camp != entry.center && !can_station( *camp, *person ) ) ) {
        return nullptr;
    }
    return person;
}

static void offer( const access &entry, const row &selection, bool use )
{
    do {
        npc_ptr person = find_person( entry, selection.person );
        if( !person || !can_order( *person ) ) {
            popup( _( "You can only offer items to a nearby companion who can respond." ) );
            return;
        }
        bool cancelled = false;
        const auto still_here = [&]() {
            return find_person( entry, selection.person ) == person && can_order( *person );
        };
        const std::string response = talker_npc( person.get() ).offer_item( use, cancelled, still_here );
        if( cancelled ) {
            if( !still_here() ) {
                popup( _( "You can no longer reach %s." ), selection.label );
            }
            return;
        }
        popup( "%1$s: %2$s", selection.label, response );
    } while( use );
}

static void visible_pack( const npc &person, const std::string &name )
{
    uilist pack;
    pack.title = string_format( _( "%s • visible equipment" ), name );
    const item_location held = person.get_wielded_item();
    if( held ) {
        pack.addentry( string_format( _( "Wielded • %s" ), item_label( *held ) ) );
    }
    for( const item_location &loc : person.get_visible_worn_items() ) {
        pack.addentry( string_format( _( "Worn • %s" ), item_label( *loc ) ) );
    }
    if( pack.entries.empty() ) {
        popup( _( "You see no equipment." ) );
    } else {
        pack.query();
    }
}

using order = void ( * )( npc & );

static void personal_orders( const access &entry, character_id id )
{
    using namespace talk_function;
    const std::vector<std::pair<std::string, order>> options = {
        { _( "Sort loot" ), sort_loot }, { _( "Construct blueprints" ), do_construction },
        { _( "Mine" ), do_mining }, { _( "Mop" ), do_mopping },
        { _( "Read a book" ), do_read }, { _( "Read an e-book" ), do_eread },
        { _( "Read carried books" ), do_read_repeatedly }, { _( "Study in a zone" ), do_study },
        { _( "Strip vehicles" ), do_vehicle_deconstruct }, { _( "Repair vehicles" ), do_vehicle_repair },
        { _( "Chop planks" ), do_chop_plank }, { _( "Cut trees" ), do_chop_trees },
        { _( "Butcher" ), do_butcher }, { _( "Dissect" ), do_dissect },
        { _( "Fish" ), do_fishing }, { _( "Farm" ), do_farming },
        { _( "Disassemble" ), do_disassembly }, { _( "Craft" ), do_craft }
    };
    uilist tasks;
    tasks.title = _( "One-time order" );
    for( size_t i = 0; i < options.size(); ++i ) {
        tasks.addentry( i, true, MENU_AUTOASSIGN, options[i].first );
    }
    tasks.query();
    npc_ptr person = find_person( entry, id );
    if( person && can_order( *person ) && idle_for_order( *person ) &&
        tasks.ret >= 0 && static_cast<size_t>( tasks.ret ) < options.size() ) {
        options[tasks.ret].second( *person );
    }
}

void person_actions( const access &entry, const row &selection, bool station, bool edit, bool give )
{
    const character_id id = selection.person;
    npc_ptr person = find_person( entry, id );
    basecamp *camp = entry.resolve();
    if( !person || !camp ) {
        return;
    }
    if( give ) {
        offer( entry, selection, true );
        return;
    }
    enum choice {
        inspect, talk, use, hold, trade, pack, rules, pickup, order_once, stop, guard,
        travel, mount, dismount, post, follow, resume, unassign, duties
    };
    const bool local = in_person( *person );
    const bool available = can_order( *person );
    const bool posted = person->assigned_camp == entry.center;
    const bool idle = available && idle_for_order( *person );
    uilist actions;
    actions.title = selection.label;
    actions.text = status_of( *camp, *person );
    if( !available ) {
        actions.text += "\n" + std::string(
                            _( "They must be present, willing and able to hear you for orders." ) );
    } else if( camp_radio::on_squad( *person ) ) {
        actions.text += "\n" + std::string(
                            _( "They'll be available for orders after the squad returns." ) );
    } else if( !idle ) {
        actions.text += "\n" + std::string(
                            _( "Finish or stop the current task before giving a new one." ) );
    }
    actions.addentry( inspect, true, 'i', _( "Inspect" ) );
    actions.addentry( talk, local, 't', _( "Talk" ) );
    actions.addentry( use, available, 'u', _( "Give to use" ) );
    actions.addentry( hold, available, 'h', _( "Hold this" ) );
    actions.addentry( trade, available, 'T', _( "Trade" ) );
    actions.addentry( pack, available, 'p', _( "Inspect pack" ) );
    actions.addentry( rules, available, 'r', _( "Follower rules" ) );
    actions.addentry( pickup, available, 'P', _( "Pickup list" ) );
    actions.addentry( order_once, idle, 'o', _( "One-time order" ) );
    actions.addentry( stop, available && person->has_activity(), 's', _( "Stop current activity" ) );
    actions.addentry( guard, idle, 'g', _( "Guard here" ) );
    actions.addentry( travel, idle, 'm', _( "Go to location" ) );
    if( person->is_mounted() ) {
        actions.addentry( dismount, idle, 'd', _( "Dismount" ) );
    } else {
        actions.addentry( mount, idle, 'd', _( "Find a mount" ) );
    }
    if( posted ) {
        if( !person->is_following() ) {
            actions.addentry( follow, idle, 'f', _( "Come with me • keep post" ) );
        }
        actions.addentry( resume, idle && person->mission != NPC_MISSION_CAMP_RESIDENT, 'b',
                          _( "Return to duties" ) );
        if( edit ) {
            actions.addentry( duties, true, 'j', _( "Edit duties" ) );
        }
        if( station ) {
            actions.addentry( unassign, idle, 'x', _( "Unassign from camp" ) );
        }
    } else if( station ) {
        actions.addentry( post, idle && can_station( *camp, *person ), 'a', _( "Station here" ) );
    }
    actions.query();
    person = find_person( entry, id );
    camp = entry.resolve();
    if( actions.ret < 0 || !person || !camp || posted != ( person->assigned_camp == entry.center ) ) {
        return;
    }
    if( actions.ret == inspect ) {
        person->disp_info();
    } else if( actions.ret == talk && in_person( *person ) ) {
        get_avatar().talk_to( get_talker_for( *person ) );
    } else if( actions.ret == duties && posted && edit ) {
        edit_worker( *camp, id );
    } else if( can_order( *person ) ) {
        if( actions.ret == use || actions.ret == hold ) {
            offer( entry, selection, actions.ret == use );
        } else if( actions.ret == trade ) {
            talk_function::start_trade( *person );
        } else if( actions.ret == pack ) {
            visible_pack( *person, selection.label );
        } else if( actions.ret == rules ) {
            follower_rules_ui().draw_follower_rules_ui( person.get() );
        } else if( actions.ret == pickup ) {
            talk_function::set_npc_pickup( *person );
        } else if( actions.ret == stop && person->has_activity() ) {
            talk_function::revert_activity( *person );
        } else if( idle_for_order( *person ) ) {
            switch( actions.ret ) {
                case order_once:
                    personal_orders( entry, id );
                    break;
                case guard:
                    talk_function::assign_guard( *person );
                    break;
                case travel:
                    talk_function::goto_location( *person );
                    break;
                case mount:
                    if( !person->is_mounted() ) {
                        talk_function::find_mount( *person );
                    }
                    break;
                case dismount:
                    if( person->is_mounted() ) {
                        talk_function::dismount( *person );
                    }
                    break;
                case post:
                    if( station && can_station( *camp, *person ) ) {
                        talk_function::assign_camp( *person );
                    }
                    break;
                case follow:
                    if( posted && !person->is_following() ) {
                        camp->interrupt_patrol_worker( id, camp_patrol_interrupt_reason::explicit_reassignment );
                        talk_function::stop_guard( *person );
                    }
                    break;
                case resume:
                    if( posted ) {
                        talk_function::return_to_camp_duties( *person );
                    }
                    break;
                case unassign:
                    if( posted && station && query_yn( _( "Release %1$s from %2$s and have them follow you?" ),
                                                       selection.label, camp->camp_name() ) ) {
                        person = find_person( entry, id );
                        if( person && person->assigned_camp == entry.center && can_order( *person ) &&
                            idle_for_order( *person ) ) {
                            camp->remove_assignee( id );
                            talk_function::stop_guard( *person );
                        }
                    }
                    break;
            }
        }
    }
}

} // namespace camp_board
