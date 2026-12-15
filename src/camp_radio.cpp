#include "camp_radio.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>
#include <sstream>
#include <utility>

#include "avatar.h"
#include "basecamp.h"
#include "camp_board.h"
#include "camp_board_model.h"
#include "cata_utility.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "npc.h"
#include "output.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "radio_contacts.h"
#include "radio_meeting_travel.h"
#include "string_formatter.h"
#include "translations.h"
#include "uilist.h"
#include "value_ptr.h"
#include "visitable.h"

static const faction_id faction_your_followers( "your_followers" );

namespace camp_radio
{

static const std::string listening_channel = "two_way_listening_channel";

static bool owned( basecamp &camp )
{
    return camp.is_valid() && camp.get_owner() == faction_your_followers &&
           camp.allowed_access_by( get_avatar() );
}

int channel( const item &radio )
{
    const int frequency = radio.get_var( listening_channel, 0 );
    return frequency > 0 && frequency <= radio_contacts::channel_count &&
           radio_contacts::powered( radio ) ? frequency : 0;
}

bool tune( item_location radio, int frequency )
{
    if( !radio || !radio.held_by( get_avatar() ) || !radio_contacts::powered( *radio ) ||
        frequency < 0 || frequency > radio_contacts::channel_count ) {
        return false;
    }
    if( frequency == 0 ) {
        radio->erase_var( listening_channel );
    } else {
        radio->set_var( listening_channel, frequency );
    }
    return true;
}

static bool can_give( const item_location &radio )
{
    if( !radio || !radio_contacts::powered( *radio ) || !radio.held_by( get_avatar() ) ||
        radio->is_irremovable() || !camp_board::available_package( *radio, faction_your_followers ) ) {
        return false;
    }
    return !radio->has_item_with( []( const item & it ) {
        return it.active || !it.has_no_links() || it.mission_id >= 0;
    } );
}

bool install( const camp_board::access &entry, item_location radio, int frequency )
{
    basecamp *camp = entry.resolve();
    if( !entry.board || entry.radio || !camp || !owned( *camp ) || camp->accessed_by_radio() ||
        camp->installed_radio || frequency < 1 || frequency > radio_contacts::channel_count ||
        !camp_board::may_commit( camp ) || !can_give( radio ) ) {
        return false;
    }
    item donated = radio.detach();
    if( donated.is_null() ) {
        return false;
    }
    donated.set_var( listening_channel, frequency );
    // The installation is permanent. Keep the actual set and its cell outside
    // crafting stock and item processing, so camp power never drains the cell.
    camp->installed_radio = cata::make_value<item>( std::move( donated ) );
    return true;
}

void offer_installation( const camp_board::access &entry )
{
    basecamp *camp = entry.resolve();
    if( !entry.board || !camp || !owned( *camp ) || camp->installed_radio ) {
        return;
    }
    std::vector<item_location> radios;
    get_avatar().visit_carried( [&]( const item_location & loc ) {
        if( can_give( loc ) ) {
            radios.push_back( loc );
        }
        return VisitResponse::NEXT;
    } );
    if( radios.empty() ) {
        popup( "%s", _( "Bring a working two-way radio with a charged battery.  Unplug it first." ) );
        return;
    }
    const auto description = []( const item_location & loc ) {
        std::string label = string_format( _( "%1$s · %2$d charges · %3$s" ), loc->tname(),
                                           loc->ammo_remaining(), loc.describe( &get_avatar() ) );
        if( const int listening = channel( *loc ) ) {
            label += string_format( _( " · listening on channel %02d" ), listening );
        }
        return label;
    };
    int selected = 0;
    if( radios.size() > 1 ) {
        uilist menu;
        menu.title = _( "Which radio will you leave here?" );
        for( const item_location &loc : radios ) {
            menu.addentry( description( loc ) );
        }
        menu.query();
        selected = menu.ret;
        if( selected < 0 || static_cast<size_t>( selected ) >= radios.size() ) {
            return;
        }
    }
    std::set<int> used;
    for( const tripoint_abs_omt &pos : get_avatar().camps ) {
        const basecamp *other = camp_board::at_center( pos );
        if( other && other->installed_radio ) {
            used.insert( channel( *other->installed_radio ) );
        }
    }
    int frequency = 1;
    while( frequency < radio_contacts::channel_count && used.count( frequency ) ) {
        ++frequency;
    }
    if( query_yn(
            _( "Permanently give %1$s to %2$s?  The camp will keep it charged on channel %3$02d.  You'll need another radio to listen." ),
            description( radios[selected] ), camp->camp_name(), frequency ) &&
        !install( entry, radios[selected], frequency ) ) {
        popup( "%s", _( "The radio or camp is no longer available." ) );
    }
}

void record( basecamp &camp, const std::string &text )
{
    camp.watch_log.insert( camp.watch_log.begin(), to_string( calendar::turn ) + "  " + text );
    if( camp.watch_log.size() > 8 ) {
        camp.watch_log.resize( 8 );
    }
}

static std::string squad_status( const basecamp &camp )
{
    if( !camp.radio_squad ) {
        return _( "No squad is out." );
    }
    const squad &team = *camp.radio_squad;
    const comp_list people = camp_board::posted_at( camp.camp_omt_pos() );
    std::vector<std::string> names;
    for( const auto &person : people ) {
        if( team.contains( person->getID() ) ) {
            names.push_back( camp_board::worker_name( *person, people ) );
        }
    }
    const std::string where = team.destination.to_string();
    const std::string who = enumerate_as_string( names );
    if( team.returning ) {
        return team.waiting ? string_format( _( "%1$s heading home from %2$s." ), who, where ) :
               string_format( _( "%1$s heading home.  We couldn't gather at %2$s in time." ), who, where );
    }
    if( team.waiting ) {
        return string_format( _( "%1$s on watch at %2$s until %3$s." ), who, where,
                              to_string( team.deadline ) );
    }
    return string_format( _( "%1$s heading for %2$s.  Turn back by %3$s if delayed." ),
                          who, where, to_string( team.deadline ) );
}

void add_board_rows( camp_board::content &view, basecamp &camp )
{
    using namespace camp_board;
    if( !owned( camp ) ) {
        return;
    }
    if( camp.installed_radio || ( !view.radio && examined_board( camp.camp_omt_pos() ) ) ) {
        row station;
        station.key = "camp_radio";
        station.group = _( "Camp" );
        if( camp.installed_radio ) {
            station.run = command::facility;
            station.label = _( "Camp radio" );
            station.status = string_format( _( "Channel %02d · powered" ), channel( *camp.installed_radio ) );
            station.detail = station.status + "\n" +
                             _( "Tune another charged two-way radio to this channel to call or listen for trouble.  A resident must be here to answer." )
                             +
                             "\n\n" + squad_status( camp );
        } else {
            station.run = command::install_radio;
            station.label = _( "Install a camp radio" );
            station.status = _( "No radio" );
            station.detail =
                _( "Donate one charged two-way radio.  The camp keeps it powered permanently.  Keep a second radio tuned to this camp to hear warnings and call for a squad." );
        }
        view.page( tab::administration ).push_back( std::move( station ) );
    }
    if( !camp.watch_log.empty() || camp.radio_squad ) {
        row log;
        log.run = command::facility;
        log.key = "watch_log";
        log.label = _( "Watch reports" );
        log.status = camp.radio_squad ? _( "Squad out" ) : camp.watch_log.front();
        log.detail = squad_status( camp );
        for( const std::string &message : camp.watch_log ) {
            log.detail += "\n\n" + message;
        }
        view.page( tab::overview ).push_back( std::move( log ) );
    }
}

static bool reachable( basecamp &camp )
{
    return owned( camp ) && camp.installed_radio && channel( *camp.installed_radio ) &&
           radio_contacts::in_range( get_avatar().pos_abs_omt(), camp.camp_omt_pos() );
}

bool audible( basecamp &camp )
{
    if( !reachable( camp ) || get_avatar().is_deaf() ) {
        return false;
    }
    const int frequency = channel( *camp.installed_radio );
    return get_avatar().visit_carried( [frequency]( const item_location & loc ) {
        return channel( *loc ) == frequency ? VisitResponse::ABORT : VisitResponse::NEXT;
    } ) == VisitResponse::ABORT;
}

static bool can_answer( basecamp &camp, npc &who )
{
    return who.assigned_camp == camp.camp_omt_pos() && who.is_player_ally() &&
           who.get_speed() > 0 && !who.is_fake() && camp.allowed_access_by( who ) &&
           camp_board::can_dispatch( camp, who ) && !who.in_sleep_state() && !who.is_mute() &&
           !who.is_deaf() && !who.is_enemy() && !who.is_following() && !who.duty_incapacitated() &&
           camp_board::at_site( who.pos_abs_omt() ) == &camp;
}

npc *contact::resolve() const
{
    basecamp *camp = camp_board::at_center( center );
    if( !camp || !audible( *camp ) || channel( *camp->installed_radio ) != frequency ||
        camp->installed_radio->uid().get_value() != installation || get_avatar().is_mute() ) {
        return nullptr;
    }
    npc *person = g->find_npc( speaker );
    return person && can_answer( *camp, *person ) ? person : nullptr;
}

std::vector<contact> stations()
{
    std::vector<contact> result;
    for( const tripoint_abs_omt &pos : get_avatar().camps ) {
        if( !radio_contacts::in_range( get_avatar().pos_abs_omt(), pos ) ) {
            continue;
        }
        basecamp *camp = camp_board::at_center( pos );
        if( !camp || !reachable( *camp ) ) {
            continue;
        }
        for( const npc_ptr &who : camp_board::posted_at( pos ) ) {
            if( can_answer( *camp, *who ) ) {
                result.push_back( { pos, channel( *camp->installed_radio ), who->getID(),
                                    camp->camp_name() + " · " + who->get_name(),
                                    camp->installed_radio->uid().get_value() } );
                break;
            }
        }
    }
    return result;
}

bool squad::contains( character_id id ) const
{
    return std::find( members.begin(), members.end(), id ) != members.end();
}

void squad::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "members", members );
    json.member( "destination", destination );
    json.member( "deadline", deadline );
    json.member( "waiting", waiting );
    json.member( "returning", returning );
    json.end_object();
}

void squad::deserialize( const JsonObject &data )
{
    data.read( "members", members );
    data.read( "destination", destination );
    data.read( "deadline", deadline );
    data.read( "waiting", waiting );
    data.read( "returning", returning );
}

static basecamp *squad_home( const npc &who )
{
    basecamp *camp = who.assigned_camp ? camp_board::at_center( *who.assigned_camp ) : nullptr;
    return camp && camp->radio_squad && camp->radio_squad->contains( who.getID() ) ? camp : nullptr;
}

bool on_squad( const npc &who )
{
    return squad_home( who ) != nullptr;
}

bool free_resident( const basecamp &camp, const npc &person )
{
    return person.mission == NPC_MISSION_CAMP_RESIDENT && !person.is_fake() &&
           person.is_player_ally() &&
           !person.is_following() && !person.is_enemy() && !person.in_sleep_state() &&
           !person.duty_incapacitated() && person.get_speed() > 0 && !person.in_vehicle &&
           !person.is_mounted() && !person.has_camp_patrol_order() && !person.goto_to_this_pos &&
           !person.has_activity() && person.activity.is_null() && !person.has_destination_activity() &&
           !person.has_destination() && person.get_committed_goal().empty() &&
           !person.get_suspended_task() && !person.has_active_alarm_response() &&
           !person.has_active_operation_duty() && !person.has_llm_intent_actions() &&
           !person.has_active_llm_action_status() &&
           camp_board::can_dispatch( camp, person ) && camp_board::at_site( person.pos_abs_omt() ) == &camp;
}

call::call( const contact &station ) : station( station )
{
}

std::string call::greeting() const
{
    const basecamp *camp = camp_board::at_center( station.center );
    if( !camp || !station.resolve() ) {
        return _( "No reply." );
    }
    const std::string report = camp->watch_log.empty() ? "" : "\n" + camp->watch_log.front();
    return camp->radio_squad ? squad_status( *camp ) + report :
           std::string(
               _( "We're listening.  Need a squad?  Mark a destination on the map or say \"send two here\"." ) ) +
           report;
}

void call::reset()
{
    destination.reset();
    count.reset();
    volunteers.clear();
    review.clear();
    asking = false;
}

const std::string &call::proposal() const
{
    return review;
}

std::string call::prepare()
{
    volunteers.clear();
    review.clear();
    asking = true;
    basecamp *camp = camp_board::at_center( station.center );
    if( !camp || !station.resolve() ) {
        reset();
        return _( "Radio contact lost." );
    }
    if( camp->radio_squad ) {
        reset();
        return squad_status( *camp );
    }
    if( destination && ( destination->is_invalid() || destination->z() != station.center.z() ||
                         !radio_contacts::in_range( station.center, *destination ) ||
                         camp_board::at_site( *destination ) == camp ||
                         ( *destination != get_avatar().pos_abs_omt() &&
                           overmap_buffer.seen( *destination ) == om_vision_level::unseen ) ) ) {
        destination.reset();
        return _( "Pick a known place outside camp on this level, within radio range of camp." );
    }
    const comp_list people = camp_board::posted_at( station.center );
    std::vector<npc *> crew;
    npc *operator_on_watch = nullptr;
    int guards = 0;
    for( const npc_ptr &who : people ) {
        if( free_resident( *camp, *who ) ) {
            if( who->getID() == station.speaker ) {
                operator_on_watch = who.get();
            } else {
                crew.push_back( who.get() );
            }
        } else if( ( who->is_guarding() || who->is_patrolling() ) && !who->duty_incapacitated() &&
                   can_answer( *camp, *who ) ) {
            ++guards;
        }
    }
    // Keep the operator home unless another guard is already on duty.
    if( operator_on_watch ) {
        crew.push_back( operator_on_watch );
    }
    const int available = static_cast<int>( crew.size() ) - ( guards ? 0 : 1 );
    if( available < 1 ) {
        reset();
        return _( "I can't spare anyone.  We need a guard here and the others aren't free." );
    }
    if( count && *count < 1 ) {
        count.reset();
        return string_format( _( "Give me one number between 1 and %d.  How many people?" ), available );
    }
    if( count && *count > available ) {
        count.reset();
        return string_format( _( "We won't leave camp unguarded.  I can spare %d at most.  How many?" ),
                              available );
    }
    if( !destination ) {
        return count ? _( "Where to?  Mark the map or say \"here\"." ) :
               _( "Where to, and how many people?  Mark the map or say \"here\", then give a number." );
    }
    if( !count ) {
        return string_format( _( "How many people should I send to %1$s?  I can spare up to %2$d." ),
                              destination->to_string(), available );
    }
    crew.resize( *count );
    if( !radio_meeting::route_squad( crew, *destination, station.center, false ) ) {
        destination.reset();
        return _( "We can't confirm a safe route there and back.  Pick another place." );
    }
    std::vector<std::string> names;
    for( const npc *who : crew ) {
        volunteers.push_back( who->getID() );
        names.push_back( camp_board::worker_name( *who, people ) );
    }
    review = string_format(
                 _( "Send %1$s from %2$s to %3$s?  They'll stand watch for two hours there, then come home." ),
                 enumerate_as_string( names ), camp->camp_name(), destination->to_string() );
    return review + "  " + _( "Confirm dispatch or say \"cancel\"." );
}

std::string call::select( const tripoint_abs_omt &where )
{
    if( where.is_invalid() ) {
        reset();
        return _( "Canceled.  Nobody is leaving." );
    }
    destination = where;
    return prepare();
}

std::optional<std::string> call::respond( const std::string &line )
{
    // Natural language can only draft a plan. The native map and review
    // controls resolve ambiguous places and authorize the exact party.
    std::string words = line;
    for( char &ch : words ) {
        const unsigned char byte = static_cast<unsigned char>( ch );
        ch = std::ispunct( byte ) && ch != '-' && ch != '\'' ? ' ' :
             static_cast<char>( std::tolower( byte ) );
    }
    std::istringstream input( words );
    bool send = false;
    bool here = false;
    bool status = false;
    std::optional<int> size;
    const std::vector<std::string> numbers = { "zero", "one", "two", "three", "four", "five",
                                               "six", "seven", "eight", "nine", "ten"
                                             };
    std::string previous;
    for( std::string word; input >> word; previous = word ) {
        if( word == "cancel" || word == "stop" || word == "nevermind" || word == "no" ||
            word == "not" || word == "never" || word == "dont" || word == "don't" ) {
            reset();
            return _( "Standing down.  No new orders." );
        }
        send |= word == "squad" || word == "send" || word == "dispatch" || word == "reinforcements";
        here |= word == "here" || ( previous == "to" && word == "me" ) ||
                ( previous == "my" && ( word == "position" || word == "location" ) );
        status |= word == "status" || word == "report";
        const auto found = std::find( numbers.begin(), numbers.end(), word );
        int number = 0;
        const std::from_chars_result parsed = std::from_chars( word.data(), word.data() + word.size(),
                                              number );
        if( found != numbers.end() || ( parsed.ec == std::errc{} &&
                                        parsed.ptr == word.data() + word.size() ) ) {
            size = size ? 0 : found != numbers.end() ? static_cast<int>( found - numbers.begin() ) : number;
        }
    }
    if( !station.resolve() ) {
        reset();
        return _( "Radio contact lost." );
    }
    if( status ) {
        reset();
        const basecamp &camp = *camp_board::at_center( station.center );
        return squad_status( camp ) + ( camp.watch_log.empty() ? "" : "\n" + camp.watch_log.front() );
    }
    if( !send && ( !asking || ( !here && !size ) ) ) {
        reset();
        return std::nullopt;
    }
    if( send && !review.empty() ) {
        reset();
    }
    if( here ) {
        destination = get_avatar().pos_abs_omt();
    }
    if( size ) {
        count = size;
    }
    return prepare();
}

std::string call::confirm( bool accepted )
{
    if( !accepted || review.empty() || !destination || !station.resolve() ) {
        reset();
        return _( "No dispatch." );
    }
    const auto expected = volunteers;
    const std::string question = review;
    prepare();
    if( expected != volunteers || question != review ) {
        reset();
        return _( "The plan changed.  Ask again before we leave." );
    }
    basecamp &camp = *camp_board::at_center( station.center );
    std::vector<npc *> crew;
    for( const character_id id : volunteers ) {
        npc *who = g->find_npc( id );
        if( !who || !free_resident( camp, *who ) ) {
            reset();
            return _( "Someone's no longer free.  No dispatch." );
        }
        crew.push_back( who );
    }
    if( !radio_meeting::route_squad( crew, *destination, station.center, true ) ) {
        reset();
        return _( "The route is blocked.  We're staying here." );
    }
    camp.radio_squad = squad{ volunteers, *destination, calendar::turn + 6_hours };
    reset();
    return squad_status( camp );
}

bool arrive( npc &who )
{
    basecamp *camp = squad_home( who );
    if( !camp ) {
        return false;
    }
    const squad &team = *camp->radio_squad;
    const tripoint_abs_omt target = team.returning ? camp->camp_omt_pos() : team.destination;
    if( who.pos_abs_omt() == target ) {
        radio_meeting::maintain_squad_route( who, target, team.returning );
    }
    // Exhausting a path elsewhere is not arrival. The travel service replans.
    return true;
}

void service_squads( comp_list &candidates )
{
    for( const tripoint_abs_omt &center : get_avatar().camps ) {
        basecamp *camp = camp_board::at_center( center );
        if( !camp || !camp->radio_squad ) {
            continue;
        }
        squad &team = *camp->radio_squad;
        comp_list crew;
        std::vector<character_id> remaining;
        const std::set<character_id> followers = g->get_follower_list();
        const bool ours = owned( *camp );
        bool gathered = true;
        bool searched = false;
        for( const character_id id : team.members ) {
            npc_ptr who = overmap_buffer.find_npc( id );
            if( !who && !searched ) {
                // A save between legs can leave the traveler's overmap unloaded.
                // Use the same bounded lookup as a radio meeting, without generating terrain.
                overmap_buffer.get_npcs_near_omt( center, radio_contacts::radio_range_omt );
                searched = true;
                who = overmap_buffer.find_npc( id );
            }
            if( !who && followers.count( id ) && ours ) {
                gathered = false;
                remaining.push_back( id );
                continue;
            }
            if( !who || who->is_dead() || who->assigned_camp != center || !who->is_player_ally() ||
                who->has_companion_mission() || who->is_following() ) {
                continue;
            }
            if( !ours || !followers.count( id ) ) {
                radio_meeting::maintain_squad_route( *who, who->pos_abs_omt(), true );
                continue;
            }
            if( team.returning && who->pos_abs_omt() == center ) {
                radio_meeting::maintain_squad_route( *who, center, true );
                who->guard_pos.reset();
                who->set_mission( NPC_MISSION_CAMP_RESIDENT );
                continue;
            }
            gathered &= who->pos_abs_omt() == team.destination;
            remaining.push_back( id );
            crew.push_back( who );
        }
        team.members = std::move( remaining );
        if( team.members.empty() ) {
            camp->radio_squad.reset();
            record( *camp, _( "Squad duty ended." ) );
            continue;
        }
        if( !team.returning && calendar::turn >= team.deadline ) {
            team.returning = true;
        } else if( !team.returning && !team.waiting && gathered ) {
            team.waiting = true;
            team.deadline = calendar::turn + 2_hours;
        }
        for( const npc_ptr &who : crew ) {
            radio_meeting::maintain_squad_route( *who, team.returning ? center : team.destination,
                                                 team.returning );
            if( std::find( candidates.begin(), candidates.end(), who ) == candidates.end() ) {
                candidates.push_back( who );
            }
        }
    }
}

} // namespace camp_radio
