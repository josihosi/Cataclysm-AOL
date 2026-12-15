#include "camp_radio.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <iterator>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

#include "avatar.h"
#include "basecamp.h"
#include "camp_board.h"
#include "camp_board_model.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "game.h"
#include "input_popup.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "npc.h"
#include "output.h"
#include "overmap.h"
#include "overmap_ui.h"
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

static bool known_destination( const basecamp &camp, const tripoint_abs_omt &where )
{
    const tripoint_abs_omt center = camp.camp_omt_pos();
    return !where.is_invalid() && where.z() == center.z() &&
           radio_contacts::in_range( center, where ) && camp_board::at_site( where ) != &camp &&
           ( where == get_avatar().pos_abs_omt() || overmap_buffer.seen( where ) != om_vision_level::unseen );
}

static std::string position_name( const std::string &label, const tripoint_abs_omt &where )
{
    if( where.is_invalid() ) {
        return string_format( _( "Position %s (unavailable)" ), label );
    }
    return string_format( _( "Position %1$s %2$s" ), label, where.to_string() );
}

static std::string clean_label( const std::string &text )
{
    std::istringstream input( text );
    std::string result;
    for( std::string word; input >> word; ) {
        if( !result.empty() ) {
            result += " ";
        }
        result += word;
    }
    return result;
}

static constexpr int max_label_width = 24;

static bool valid_label( std::string_view name )
{
    const int width = utf8_width( name );
    if( width < 1 || width > max_label_width || name.front() == '-' ) {
        return false;
    }
    for( const unsigned char c : name ) {
        if( c < 128 && !std::isalnum( c ) && c != ' ' && c != '-' ) {
            return false;
        }
    }
    // Keep multi-destination requests distinguishable from a single name.
    for( const std::string &word : string_split( to_lower_case( name ), ' ' ) ) {
        if( word == "and" || word == "or" || word == "here" || word == "position" ) {
            return false;
        }
    }
    return true;
}

static void add_camp_pins( ui::omap::point_markers &markers, const basecamp &camp )
{
    for( const auto &[label, where] : camp.map_positions ) {
        if( valid_label( label ) && known_destination( camp, where ) ) {
            // Overmap note symbols are a single byte. Keep the full label on hover.
            const char symbol = std::isalnum( static_cast<unsigned char>( label.front() ) ) ?
                                std::toupper( static_cast<unsigned char>( label.front() ) ) : '*';
            markers.add_camp_pin( where, symbol, string_format( _( "Camp %1$s · %2$s" ),
                                  camp.camp_name(), position_name( label, where ) ) );
        }
    }
}

void add_map_pins( ui::omap::point_markers &markers )
{
    for( const tripoint_abs_omt &center : get_avatar().camps ) {
        basecamp *camp = camp_board::at_center( center );
        if( camp && owned( *camp ) ) {
            add_camp_pins( markers, *camp );
        }
    }
}

static ui::omap::point_markers pins( const basecamp &camp )
{
    ui::omap::point_markers markers;
    add_camp_pins( markers, camp );
    return markers;
}

void manage_positions( const camp_board::access &entry )
{
    basecamp *camp = entry.resolve();
    const auto at_board = [&]() {
        return entry.board && !entry.radio && camp_board::examined_board( entry.center ) == entry.board &&
               camp && entry.resolve() == camp && owned( *camp ) &&
               !camp->accessed_by_radio() && camp_board::may_commit( camp );
    };
    while( at_board() ) {
        // A map or text prompt can outlive the board selection. Do not retain
        // iterators into the camp or overwrite a later edit on return.
        const auto saved = camp->map_positions;
        uilist list;
        list.title = string_format( _( "Map positions · %s" ), camp->camp_name() );
        list.addentry( 0, true, '+', _( "Add position" ) );
        for( const auto &[name, point] : saved ) {
            list.addentry( position_name( name, point ) );
        }
        list.query();
        if( list.ret < 0 || static_cast<size_t>( list.ret ) > saved.size() || !at_board() ) {
            return;
        }
        enum { add, move, rename, remove };
        int action = add;
        const auto previous = list.ret ? std::next( saved.begin(), list.ret - 1 ) : saved.end();
        std::string label;
        tripoint_abs_omt where = camp->camp_omt_pos();
        if( previous != saved.end() ) {
            label = previous->first;
            where = previous->second;
            uilist edit;
            edit.title = position_name( label, where );
            edit.addentry( move, true, 'm', _( "Move position" ) );
            edit.addentry( rename, true, 'r', _( "Rename position" ) );
            edit.addentry( remove, true, 'd', _( "Remove position" ) );
            edit.query();
            action = edit.ret;
            if( action < move || action > remove || !at_board() ) {
                continue;
            }
        }
        if( action == add || action == move ) {
            const tripoint_abs_omt origin = known_destination( *camp, where ) ? where : entry.center;
            const std::string prompt = string_format(
                                           _( "Choose a known tile outside camp on this level, within %d tiles of camp." ),
                                           radio_contacts::radio_range_omt );
            where = ui::omap::choose_point( prompt, origin, false, INT_MAX, pins( *camp ) );
            if( where.is_invalid() || !at_board() ) {
                continue;
            }
            if( !known_destination( *camp, where ) ) {
                popup( "%s", _( "Pick a known place outside camp on this level, within radio range of camp." ) );
                continue;
            }
        }
        if( action == add || action == rename ) {
            if( action == add ) {
                for( char c = 'A'; c <= 'Z'; ++c ) {
                    const std::string candidate( 1, c );
                    if( !saved.count( candidate ) && !saved.count( to_lower_case( candidate ) ) ) {
                        label = candidate;
                        break;
                    }
                }
            }
            string_input_popup_imgui input( 40, label, _( "Position label" ) );
            input.set_max_input_length( max_label_width );
            input.set_description( string_format( _( "Name %s for this camp.  Try A, East Gate or Hill 2." ),
                                                  where.to_string() ) );
            label = clean_label( input.query() );
            if( input.cancelled() ) {
                continue;
            }
            if( !valid_label( label ) ) {
                popup( "%s",
                       _( "Use a short name with letters, numbers, spaces or hyphens.  Avoid the words \"and\", \"or\", \"here\" and \"position\"." ) );
                continue;
            }
        } else if( action == remove && !query_yn( _( "Remove %s from this camp's map?" ),
                   position_name( label, where ) ) ) {
            continue;
        }
        if( !at_board() || camp->map_positions != saved ) {
            return;
        }
        if( action != remove ) {
            if( !known_destination( *camp, where ) ) {
                popup( "%s", _( "That position is no longer available.  Move it or pick another place." ) );
                continue;
            }
            const auto used = std::find_if( saved.begin(), saved.end(), [&]( const auto & other ) {
                return ( previous == saved.end() || previous->first != other.first ) &&
                       ( to_lower_case( other.first ) == to_lower_case( label ) || other.second == where );
            } );
            if( used != saved.end() ) {
                popup( "%s", string_format( _( "That label or location is already in use at %s." ),
                                            position_name( used->first, used->second ) ) );
                continue;
            }
        }
        if( previous != saved.end() ) {
            camp->map_positions.erase( previous->first );
        }
        if( action != remove ) {
            camp->map_positions.emplace( label, where );
        }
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
    // The squad follows the confirmed tile even if its label changes later.
    const auto marker = std::find_if( camp.map_positions.begin(), camp.map_positions.end(),
    [&]( const auto & entry ) {
        return entry.second == team.destination;
    } );
    const std::string where = marker == camp.map_positions.end() ? team.destination.to_string() :
                              position_name( marker->first, team.destination );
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
    const bool at_board = !view.radio && examined_board( camp.camp_omt_pos() );
    if( camp.installed_radio || at_board ) {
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
    if( at_board ) {
        row positions;
        positions.run = command::map_positions;
        positions.key = "map_positions";
        positions.group = _( "Camp" );
        positions.label = _( "Map positions" );
        positions.status = string_format( _( "%d saved" ), camp.map_positions.size() );
        positions.detail =
            _( "Add a position on the map or select one to move, rename or remove.  On this camp's radio, say \"send two to Position A\" or ask for \"positions\"." );
        for( const auto &[label, where] : camp.map_positions ) {
            positions.detail += "\n" + position_name( label, where );
        }
        view.page( tab::administration ).push_back( std::move( positions ) );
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

static auto find_position( const basecamp &camp, std::string_view name )
{
    const auto &positions = camp.map_positions;
    auto match = positions.end();
    const std::string key = to_lower_case( name );
    for( auto it = positions.begin(); it != positions.end(); ++it ) {
        if( to_lower_case( clean_label( it->first ) ) == key ) {
            if( match != positions.end() ) {
                return positions.end();
            }
            match = it;
        }
    }
    return match;
}

std::string call::position_context( const npc &speaker ) const
{
    const basecamp *camp = camp_board::at_center( station.center );
    if( !camp || station.resolve() != &speaker ) {
        return {};
    }
    // Take a fresh snapshot on the game thread. A station is identified by its
    // installation and operator, never by a nearby camp or a personal note.
    std::string result;
    for( const auto &[label, where] : camp->map_positions ) {
        if( valid_label( label ) && known_destination( *camp, where ) &&
            find_position( *camp, label ) != camp->map_positions.end() ) {
            result += "\nPosition \"" + label + "\" = " + where.to_string();
        }
    }
    return result.empty() ? "\nNone." : result;
}

static std::string position_list( const basecamp &camp )
{
    std::vector<std::string> places;
    places.reserve( camp.map_positions.size() );
    for( const auto &[label, where] : camp.map_positions ) {
        places.push_back( position_name( label, where ) );
    }
    if( places.empty() ) {
        return _( "No positions saved.  Add one at the bulletin board.  You can pick a destination on the map for this trip." );
    }
    return string_format( _( "%1$s has %2$s." ), camp.camp_name(), enumerate_as_string( places ) );
}

std::string call::greeting() const
{
    const basecamp *camp = camp_board::at_center( station.center );
    if( !camp || !station.resolve() ) {
        return _( "No reply." );
    }
    const std::string report = camp->watch_log.empty() ? "" : "\n" + camp->watch_log.front();
    if( camp->radio_squad ) {
        return squad_status( *camp ) + report;
    }
    if( !camp->map_positions.empty() ) {
        return string_format(
                   _( "Need a squad?  Say \"send two to Position %s\", ask for \"positions\", or pick a destination on the map." ),
                   camp->map_positions.begin()->first ) + report;
    }
    return std::string(
               _( "We're listening.  Need a squad?  Pick a destination on the map or say \"send two here\"." ) ) +
           report;
}

void call::reset()
{
    destination.reset();
    position_label.clear();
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
    // The spoken name and the reviewed tile must still agree, including
    // after answering a count prompt or returning from the final dialog.
    if( !position_label.empty() ) {
        const auto current = find_position( *camp, position_label );
        if( current == camp->map_positions.end() || current->first != position_label ||
            current->second != destination ) {
            reset();
            return _( "That position changed.  Tell me where to send them again." );
        }
    }
    if( destination && !known_destination( *camp, *destination ) ) {
        destination.reset();
        position_label.clear();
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
        if( !camp->map_positions.empty() ) {
            return count ? _( "Where to?  Say \"Position\" and its name, pick a tile or say \"here\"." ) :
                   _( "Where to, and how many people?  Say \"Position\" and its name, pick a tile or say \"here\"." );
        }
        return count ? _( "Where to?  Pick a tile on the map or say \"here\"." ) :
               _( "Where to, and how many people?  Pick a tile on the map or say \"here\", then give a number." );
    }
    const std::string place = position_label.empty() ? destination->to_string() :
                              position_name( position_label, *destination );
    if( !count ) {
        return string_format( _( "How many people should I send to %1$s?  I can spare up to %2$d." ),
                              place, available );
    }
    crew.resize( *count );
    if( !radio_meeting::route_squad( crew, *destination, station.center, false ) ) {
        destination.reset();
        position_label.clear();
        return _( "We can't confirm a safe route there and back.  Pick another place." );
    }
    std::vector<std::string> names;
    for( const npc *who : crew ) {
        volunteers.push_back( who->getID() );
        names.push_back( camp_board::worker_name( *who, people ) );
    }
    review = string_format(
                 _( "Send %1$s from %2$s to %3$s?  They'll stand watch for two hours there, then come home." ),
                 enumerate_as_string( names ), camp->camp_name(), place );
    return review + "  " + _( "Confirm dispatch or say \"cancel\"." );
}

tripoint_abs_omt call::choose_destination() const
{
    const basecamp *camp = camp_board::at_center( station.center );
    if( !camp || !station.resolve() ) {
        return tripoint_abs_omt::invalid;
    }
    return ui::omap::choose_point( _( "Where should the squad go?" ), get_avatar().pos_abs_omt(),
                                   false, INT_MAX, pins( *camp ) );
}

std::string call::select( const tripoint_abs_omt &where )
{
    if( where.is_invalid() ) {
        reset();
        return _( "Canceled.  Nobody is leaving." );
    }
    position_label.clear();
    destination = where;
    return prepare();
}

std::optional<std::string> call::respond( const std::string &line )
{
    // Natural language can only draft a plan. The native map and review
    // controls resolve ambiguous places and authorize the exact party.
    const std::string lower = to_lower_case( line );
    std::string words = lower;
    for( char &ch : words ) {
        const unsigned char byte = static_cast<unsigned char>( ch );
        if( std::ispunct( byte ) && ch != '-' && ch != '\'' ) {
            ch = ' ';
        }
    }
    std::istringstream input( words );
    bool send = false;
    bool here = false;
    bool status = false;
    bool list_positions = false;
    bool other_place = false;
    bool alternatives = false;
    bool go = false;
    std::optional<std::string> requested;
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
        go |= word == "go";
        list_positions |= word == "positions";
        alternatives |= word == "or" || word == "and";
        other_place |= previous == "to" && word != "here" && word != "me" &&
                       word != "my" && word != "position";
        if( word == "position" ) {
            // Read the original suffix, including internal punctuation. "Hill 2"
            // is one label, and "A/B" must never turn into a match for "A B".
            std::string label = input.eof() ? "" :
                                clean_label( lower.substr( static_cast<size_t>( input.tellg() ) ) );
            const size_t end = label.find_last_not_of( ".?!, " );
            label.resize( end == std::string::npos ? 0 : end + 1 );
            if( previous != "my" || !label.empty() ) {
                other_place |= previous == "my";
                requested = label;
                break;
            }
        }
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
    if( list_positions || status ) {
        reset();
        const basecamp &camp = *camp_board::at_center( station.center );
        if( list_positions ) {
            return position_list( camp );
        }
        return squad_status( camp ) + ( camp.watch_log.empty() ? "" : "\n" + camp.watch_log.front() );
    }
    if( !requested && !send && ( !asking || ( !here && !size ) ) ) {
        reset();
        return std::nullopt;
    }
    // A new order must not inherit a headcount from a rejected position.
    // A bare "Position A" can still answer "Where to?" after "send two".
    if( ( ( send || go ) && requested ) || ( !review.empty() && ( send || requested ) ) ||
        ( !position_label.empty() && other_place ) ) {
        reset();
    }
    if( requested ) {
        const basecamp &camp = *camp_board::at_center( station.center );
        const auto match = find_position( camp, *requested );
        if( here || alternatives || other_place || !valid_label( *requested ) ||
            match == camp.map_positions.end() ) {
            reset();
            asking = true;
            count = size;
            return string_format(
                       _( "Which position?  Say \"Position\" and one exact name.  %s" ),
                       position_list( camp ) );
        }
        position_label = match->first;
        destination = match->second;
    } else if( here ) {
        position_label.clear();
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
