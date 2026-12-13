#include "npc_chat_actions.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "basecamp.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "clzones.h"
#include "line.h"
#include "llm_intent.h"
#include "math_parser_diag_value.h"
#include "npc.h"
#include "npc_chat.h"
#include "npctrade.h"
#include "output.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "string_formatter.h"
#include "talker.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"

namespace npc_chat::actions
{
namespace
{
// Ids are stable across translations. Effects and destinations identify existing
// responses, never arbitrary strings supplied by the model.
struct action {
    const char *verb;
    const char *family;
    const char *label;
    const char *effect = "";
    const char *destination = "";
};

const action personal[] = {
    { "give_use", "open", translate_marker( "Give to use" ), "npc_gets_item_to_use" },
    { "hold", "open", translate_marker( "Hold" ), "npc_gets_item" },
    { "trade", "", translate_marker( "Trade" ), "start_trade" },
    { "care", "open", translate_marker( "Use item on" ) },
    { "abilities", "open", translate_marker( "Abilities" ), "reveal_stats" },
    { "training", "open", translate_marker( "Lessons and seminars" ), "", "TALK_ALLY_ORDERS" },
    { "equipment", "open", translate_marker( "Request equipment" ), "", "TALK_SHARE_EQUIPMENT" },
    { "camp", "open", translate_marker( "Discuss camp" ), "", "TALK_CAMP" },
    { "report", "open", translate_marker( "Report a job" ), "", "TALK_MISSION_INQUIRE" },
    { "missions", "open", translate_marker( "Assigned jobs" ), "", "TALK_MISSION_LIST_ASSIGNED" },
    { "work_offers", "open", translate_marker( "Ask for work" ), "", "TALK_MISSION_LIST" },
    { "social", "open", translate_marker( "History and chitchat" ), "", "TALK_ALLY_SOCIAL" },
    { "help", "open", translate_marker( "Ask for advice" ), "", "TALK_ALLY_TUTORIAL" },
    { "leave_group", "", translate_marker( "Discuss parting ways" ), "", "TALK_LEAVE" },
};

const action orders[] = {
    { "activities", "open", translate_marker( "Current activity and tasks" ), "", "TALK_ACTIVITIES" },
    { "stop", "open", translate_marker( "Stop current activity" ), "revert_activity" },
    { "rules", "open", translate_marker( "Follower rules" ), "npc_rules_menu" },
    { "duties", "open", translate_marker( "Standing duties" ) },
    { "pickup", "open", translate_marker( "Pickup rules" ), "set_npc_pickup" },
    { "guard", "order", translate_marker( "Guard here" ), "assign_guard" },
    { "follow", "order", translate_marker( "Come with me" ), "stop_guard" },
    { "return_camp", "order", translate_marker( "Return to camp duties" ), "return_to_camp_duties" },
    { "travel", "open", translate_marker( "Travel to location" ), "goto_location" },
    { "mount", "order", translate_marker( "Find a mount" ), "find_mount" },
    { "dismount", "order", translate_marker( "Dismount" ), "dismount" },
    { "drop_unused", "open", translate_marker( "Drop unused belongings" ), "drop_items_in_place" },
};

const action tasks[] = {
    { "sort", "order", translate_marker( "Sort nearby loot" ), "sort_loot" },
    { "build", "order", translate_marker( "Build at marked sites" ), "do_construction" },
    { "mine", "order", translate_marker( "Mine" ), "do_mining" },
    { "mop", "order", translate_marker( "Mop" ), "do_mopping" },
    { "read", "open", translate_marker( "Read a book" ), "do_read" },
    { "eread", "open", translate_marker( "Read an e-book" ), "do_eread" },
    { "read_series", "order", translate_marker( "Read carried books in order" ), "do_read_repeatedly" },
    { "study", "order", translate_marker( "Study in a zone" ), "do_study" },
    { "vehicle_dismantle", "order", translate_marker( "Dismantle vehicles" ), "do_vehicle_deconstruct" },
    { "vehicle_repair", "order", translate_marker( "Repair vehicles" ), "do_vehicle_repair" },
    { "planks", "order", translate_marker( "Make planks" ), "do_chop_plank" },
    { "butcher", "order", translate_marker( "Butcher" ), "do_butcher" },
    { "trees", "order", translate_marker( "Chop trees" ), "do_chop_trees" },
    { "fish", "order", translate_marker( "Fish" ), "do_fishing" },
    { "farm", "order", translate_marker( "Farm" ), "do_farming" },
    { "disassemble", "order", translate_marker( "Disassemble items" ), "do_disassembly" },
    { "craft", "open", translate_marker( "Craft personally" ), "do_craft" },
};

const action queries[] = {
    { "nearby", "read", translate_marker( "Look nearby" ) },
    { "own_pack", "read", translate_marker( "Check own pack" ) },
    { "work", "read", translate_marker( "Current work" ) },
};

struct option {
    const action *definition = nullptr;
    std::string source;
    talk_response response;
};

using options = std::map<std::string, option>;

basecamp *authorized_camp( npc &who )
{
    if( !who.is_player_ally() || !basecamp_ai::uses_basecamp_request_routing( who ) ||
        who.has_companion_mission() ) {
        return nullptr;
    }
    const auto site = overmap_buffer.find_camp( who.assigned_camp->xy() );
    if( !site || !*site || ( *site )->camp_omt_pos() != *who.assigned_camp ||
        !( *site )->allowed_access_by( get_avatar() ) ) {
        return nullptr;
    }
    return *site;
}

// Probe a copy. The native generator owns the response arrays and can change
// the talker's selected mission, even when no response is applied.
options collect( dialogue &d, const talk_topic &topic )
{
    options result;
    if( d.by_radio || !d.has_actor( true ) || !d.has_actor( false ) ) {
        return result;
    }
    npc *who = d.actor( true )->get_npc();
    if( !who || who->is_enemy() || who->is_dead_state() || who->in_sleep_state() ) {
        return result;
    }
    const route mode = select_route( *who, topic.id );
    if( mode != route::social && mode != route::stranger ) {
        return result;
    }
    const bool ally = mode == route::social && who->is_player_ally() && !who->is_leader();
    const bool adjacent = rl_dist( who->pos_bub(), get_avatar().pos_bub() ) <= 1 &&
                          who->posz() == get_avatar().posz();
    dialogue probe( d );
    probe.missions_assigned = d.missions_assigned;
    probe.topic_stack = d.topic_stack;
    mission *selected = d.actor( true )->selected_mission();
    on_out_of_scope restore( [&]() {
        d.actor( true )->select_mission( selected );
    } );

    const auto scan = [&]( const std::string & source, bool allow_orders ) {
        probe.gen_responses( talk_topic( source ) );
        bool to_friend = false;
        for( size_t i = 0; i < probe.responses.size(); ++i ) {
            const talk_response &r = probe.responses[i];
            if( r.ignore_conditionals || ( probe.response_condition_exists[i] &&
                                          !probe.response_condition_eval[i] ) ||
                ( r.condition && !r.condition( probe ) ) || r.trial ) {
                continue;
            }
            const auto &effect = r.success.single_effect;
            const auto &next = r.success.next_topic.id;
            const bool plain = r.success.effects.empty() && !r.mission_selected;
            if( plain && next == "TALK_FRIEND" ) {
                to_friend = true;
            }
            const auto include = [&]( const action & a ) {
                if( ( *a.effect && effect == a.effect ) ||
                    ( *a.destination && next == a.destination && plain ) ) {
                    result.emplace( a.verb, option{ &a, source, r } );
                }
            };
            for( const action &a : personal ) {
                include( a );
            }
            if( allow_orders ) {
                for( const action &a : orders ) {
                    include( a );
                }
                if( source == "TALK_ACTIVITIES" && !who->get_suspended_task() &&
                    !who->has_companion_mission() ) {
                    for( const action &a : tasks ) {
                        include( a );
                    }
                }
            }
        }
        return to_friend;
    };

    const bool can_talk = scan( topic.id, ally );
    if( ally ) {
        if( topic.id != "TALK_FRIEND" && ( can_talk || topic.id == "TALK_ALLY_SOCIAL" ||
                                           topic.id == "TALK_CAMP" ) ) {
            scan( "TALK_FRIEND", true );
        }
        if( result.count( "training" ) ) {
            scan( "TALK_ALLY_ORDERS", true );
        }
        if( result.count( "activities" ) ) {
            scan( "TALK_ACTIVITIES", true );
        }
        if( result.count( "social" ) && topic.id != "TALK_ALLY_SOCIAL" ) {
            scan( "TALK_ALLY_SOCIAL", false );
        }
        for( const action &a : personal ) {
            if( adjacent && std::string( a.verb ) == "care" ) {
                result.emplace( a.verb, option{ &a, {}, {} } );
            }
        }
        if( authorized_camp( *who ) ) {
            for( const action &a : orders ) {
                if( std::string( a.verb ) == "duties" ) {
                    result.emplace( a.verb, option{ &a, {}, {} } );
                }
            }
        }
        for( const action &a : queries ) {
            result.emplace( a.verb, option{ &a, {}, {} } );
        }
        if( who->has_companion_mission() ) {
            for( const action &a : orders ) {
                result.erase( a.verb );
            }
        }
    }
    if( !adjacent ) {
        result.erase( "give_use" );
        result.erase( "hold" );
    }
    return result;
}

std::string plain_words( const std::string &line )
{
    return to_lower_case( llm_intent::normalize_item_label( line ) );
}

bool question_about_work( const std::string &line )
{
    static const std::regex question(
        R"(^(why|what|when|where|how|who|did|have|has|is|are|was|were|could we|can we)\b)" );
    return std::regex_search( plain_words( line ), question );
}

// Use the worker's own list, including disabled priorities. Never guess a row
// if the utterance mentions several duties.
std::optional<activity_id> requested_duty( const npc &who, const std::string &input )
{
    const std::string words = " " + input + " ";
    std::optional<activity_id> result;
    for( const activity_id &job : who.job.get_prioritised_vector() ) {
        const std::string label = plain_words( player_activity( job ).get_verb().translated() );
        if( ( !label.empty() && words.find( " " + label + " " ) != std::string::npos ) ||
            ( job.str() == "ACT_MOVE_LOOT" && words.find( " sort" ) != std::string::npos ) ) {
            if( result ) {
                return std::nullopt;
            }
            result = job;
        }
    }
    return result;
}

std::string work_report( npc &who, const std::string &line )
{
    if( who.fetching_item || who.activity.id().str() == "ACT_FETCH_REQUIRED" ) {
        return _( "I'm trying to collect something right now." );
    }
    if( who.activity ) {
        return string_format( _( "Current activity — %s." ), who.get_current_activity() );
    }
    const auto duty = !line.empty() && authorized_camp( who ) ?
                      requested_duty( who, plain_words( line ) ) : std::nullopt;
    if( duty && who.job.get_priority_of_job( *duty ) == 0 ) {
        return string_format( _( "%s isn't assigned to me as a standing duty." ),
                              player_activity( *duty ).get_verb().translated() );
    }
    if( ( !duty || duty->str() == "ACT_MOVE_LOOT" ) &&
        who.job.is_job_blocked( activity_id( "ACT_MOVE_LOOT" ) ) ) {
        return _( "I couldn't make progress sorting. I'll wait before trying again." );
    }
    const auto recorded = who.maybe_get_value( "npc_last_work_turn" );
    if( !recorded || !recorded->is_dbl() ) {
        return _( "I'm between tasks. I don't know what stopped the work." );
    }
    const int age = to_turns<int>( calendar::turn - calendar::turn_zero ) -
                    static_cast<int>( recorded->dbl() );
    const activity_id job( who.get_value( "npc_last_work_activity" ).str() );
    if( duty && *duty != job ) {
        return _( "I haven't checked that job recently." );
    }
    if( age < 0 || age > to_turns<int>( 1_days ) || !job.is_valid() ) {
        return _( "It's been a while. I need to check again." );
    }
    const std::string &code = who.get_value( "npc_last_work_reason" ).str();
    std::string detail = _( "I couldn't find a suitable place to work." );
    if( code == "no_path" ) {
        detail = _( "I couldn't reach the work site." );
    } else if( code == "skill" ) {
        detail = _( "I didn't have the skill for that." );
    } else if( code == "no_zone" ) {
        const zone_type_id zone( who.get_value( "npc_last_work_zone" ).str() );
        detail = zone.is_valid() ? string_format( _( "I couldn't find a %s zone." ), zone->name() ) :
                 _( "I couldn't find the required zone." );
    } else if( code == "unknown" ) {
        detail = _( "I couldn't tell what was missing." );
    }
    return string_format( _( "Last attempt at %1$s, %2$s ago — %3$s" ),
                          player_activity( job ).get_verb().translated(), to_string( age * 1_seconds ), detail );
}

std::optional<std::string> find_item( npc &who, const std::string &line, bool pack )
{
    if( !who.is_player_ally() || !who.is_active() || who.is_enemy() ) {
        return std::nullopt;
    }
    const std::string input = plain_words( line );
    static const std::regex prefix(
        R"(^(?:(?:please|hey) )?(?:(?:do|did|can|could|have|are) you (?:see|seen|spot|notice|have|got|carry|carrying|holding|find|find any)|is there|are there|where is|where s|where are|got|any)(?: an?| any| some| the)? )" );
    static const std::regex suffix(
        R"( (?:in (?:your|the) (?:pack|bag|inventory)|on you|here|nearby|around(?: here)?|anywhere)$)" );
    std::string query = std::regex_replace( std::regex_replace( input, prefix, "" ), suffix, "" );
    if( query.empty() || query == "one" || query == "it" || query == "any" ||
        query == "anything" || query == "something" ) {
        return _( "Which item do you mean?" );
    }
    const std::string key = " " + query + " ";
    const auto sightings = llm_intent::item_sightings( who, pack );
    const llm_intent::item_sighting *match = nullptr;
    for( const auto &item : sightings ) {
        const std::string name = " " + plain_words( item.name ) + " ";
        if( item.name.empty() || ( name.find( key ) == std::string::npos &&
                                   key.find( name ) == std::string::npos ) ) {
            continue;
        }
        if( match && ( match->name != item.name || match->dx != item.dx || match->dy != item.dy ) ) {
            return _( "There are several possibilities. Which one?" );
        }
        match = &item;
    }
    if( !match ) {
        return pack ? _( "I don't see that in my things." ) : _( "I don't see that around here." );
    }
    if( pack ) {
        return string_format( _( "I've got %s with me." ), match->name );
    }
    if( match->dx == 0 && match->dy == 0 ) {
        return string_format( _( "I can see %s right here." ), match->name );
    }
    return string_format( _( "I can see %1$s to my %2$s." ), match->name,
                          direction_name( direction_from( point( match->dx, match->dy ) ) ) );
}

std::optional<basecamp_ai::parsed_camp_request_reference> reference( const std::string &line )
{
    // Allow ordinary follow-up questions like "How's order 17 coming along?".
    const std::string input = plain_words( line );
    static const std::regex number( R"(\b([0-9]+)\b)" );
    std::smatch m;
    if( std::regex_search( input, m, number ) ) {
        const std::string tail = m.suffix();
        if( std::regex_search( tail, number ) ) {
            return std::nullopt;
        }
        basecamp_ai::parsed_camp_request_reference found;
        const std::string digits = m[1];
        const char *end = digits.data() + digits.size();
        if( std::from_chars( digits.data(), end, found.request_id ).ec != std::errc() ||
            found.request_id <= 0 ) {
            return std::nullopt;
        }
        found.has_request_id = true;
        return found;
    }
    return basecamp_ai::parse_heard_camp_status_query( line );
}

const camp_llm_request *requested( const basecamp &camp, const std::string &line )
{
    const auto ref = reference( line );
    if( !ref || ref->all_requests ) {
        return nullptr;
    }
    const auto &requests = camp.get_camp_requests();
    const auto hit = basecamp_ai::match_camp_request_reference( requests, *ref,
    []( const camp_llm_request & ) {
        return true;
    } );
    if( !hit.found || !hit.ambiguous_matches.empty() ) {
        return nullptr;
    }
    for( const auto &request : requests ) {
        if( request.request_id == hit.request_id ) {
            return &request;
        }
    }
    return nullptr;
}

std::string receipt( const basecamp &camp, const camp_llm_request &request )
{
    std::string result = string_format( _( "%1$s #%2$d — %3$s" ), camp.camp_name(),
                                        request.request_id, basecamp_ai::camp_request_spoken_status_bark( request ) );
    if( const auto listener = overmap_buffer.find_npc( request.heard_by_npc_id ) ) {
        result += string_format( _( " Heard by %s." ), listener->get_name() );
    }
    if( request.updated_turn < calendar::turn ) {
        result += string_format( _( " Updated %s ago." ), to_string( calendar::turn - request.updated_turn ) );
    }
    return result;
}

bool can_review( const camp_llm_request &request, const std::string &line )
{
    const std::string input = plain_words( line );
    static const std::regex approve(
        R"(^(?:please )?(?:retry|start|approve|try again|go ahead with)\b)" );
    return ( request.status == "blocked" || request.status == "awaiting_approval" ) &&
           line.find( '?' ) == std::string::npos && std::regex_search( input, approve );
}

std::optional<basecamp_ai::parsed_camp_craft_order> craft_order( const std::string &line )
{
    // Ambiguous feasibility questions cannot place an order. The existing
    // heard command parser owns supported quantities and recipe text.
    if( question_about_work( line ) || line.find_first_of( "?|=" ) != std::string::npos ) {
        return std::nullopt;
    }
    return basecamp_ai::parse_heard_camp_craft_order( line );
}

std::string camp_action( npc &who, const std::string &id, const std::string &line,
                         const confirmation &confirm )
{
    basecamp *camp = authorized_camp( who );
    if( !camp ) {
        return _( "I can't access those requests right now." );
    }
    if( id == "camp_status" ) {
        return camp_status( who, line ).value_or( _( "Which request do you mean?" ) );
    }
    if( id == "camp_craft" ) {
        const auto order = craft_order( line );
        if( !order ) {
            return _( "What should I put in for? Please say craft, the amount and the item." );
        }
        if( !confirm( string_format(
                          _( "Place a request for %1$d × %2$s at %3$s? Work may start immediately." ),
                          order->count, order->item_query, camp->camp_name() ) ) ) {
            return {};
        }
        if( authorized_camp( who ) != camp ) {
            return _( "The camp assignment changed." );
        }
        const auto &requests = camp->get_camp_requests();
        const int before = requests.empty() ? 0 : requests.back().request_id;
        if( camp->handle_heard_camp_request( who, line ) && !requests.empty() &&
            requests.back().request_id > before && requests.back().heard_by_npc_id == who.getID() ) {
            return receipt( *camp, requests.back() );
        }
        return _( "No new request was recorded. Check the recipe and quantity." );
    }
    const camp_llm_request *request = requested( *camp, line );
    if( !request || !can_review( *request, line ) ) {
        return _( "I don't have a matching request ready to start or retry." );
    }
    const int number = request->request_id;
    const time_point updated = request->updated_turn;
    const std::string previous = request->status;
    if( !confirm( string_format( _( "%s\nTry to start this request?" ),
                                 receipt( *camp, *request ) ) ) ) {
        return {};
    }
    request = authorized_camp( who ) == camp ? requested( *camp, line ) : nullptr;
    if( !request || request->request_id != number || updated != request->updated_turn ||
        previous != request->status || !can_review( *request, line ) ) {
        return _( "That request changed. Ask again." );
    }
    camp->approve_crafting_request( number );
    request = requested( *camp, line );
    return request ? receipt( *camp, *request ) : _( "That request is no longer available." );
}

template<size_t N>
std::string pick( const options &allowed, const action ( &group )[N], const std::string &title )
{
    uilist menu;
    menu.text = title;
    for( size_t i = 0; i < N; ++i ) {
        const action &a = group[i];
        if( allowed.count( a.verb ) ) {
            menu.addentry( static_cast<int>( i ), true, MENU_AUTOASSIGN, _( a.label ) );
        }
    }
    menu.query();
    return menu.ret >= 0 && static_cast<size_t>( menu.ret ) < N ? group[menu.ret].verb : "";
}

template<size_t N>
bool contains( const options &allowed, const action ( &group )[N] )
{
    return std::any_of( std::begin( group ), std::end( group ), [&]( const action & a ) {
        return allowed.count( a.verb );
    } );
}

bool in_family( const action &a, const std::string &family )
{
    return *a.family && family == a.family;
}

} // namespace

std::optional<std::string> inspect( npc &who, const std::string &line )
{
    const std::string text = plain_words( line );
    // Ambient check-ins and requests for work go through ordinary speech.
    static const std::regex other(
        R"(\b(work|jobs?|quests?|missions?|orders?|camp|news|time|plans?|advice|questions?|people|survivors?|friends?|anyone|someone|you|we|they|he|she)\b)" );
    const auto you = text.find( " you " );
    if( std::regex_search( you == std::string::npos ? text : text.substr( you + 5 ), other ) ) {
        return std::nullopt;
    }
    static const std::regex pack( R"(^(?:(?:please|hey) )?(?:(?:do|did) you have|(?:have you )?got|are you (?:carrying|holding)) )" );
    static const std::regex nearby( R"(^(?:(?:please|hey) )?(?:(?:do|did|can|could|have) you (?:see|seen|spot|notice)|is there|are there|where is|where s|where are) )" );
    if( std::regex_search( text, pack ) ) {
        return find_item( who, line, true );
    }
    if( std::regex_search( text, nearby ) ) {
        return find_item( who, line, false );
    }
    return std::nullopt;
}

std::optional<std::string> camp_status( npc &who, const std::string &line )
{
    basecamp *camp = authorized_camp( who );
    if( !camp ) {
        return std::nullopt;
    }
    const auto parsed = basecamp_ai::parse_heard_camp_status_query( line );
    if( parsed && parsed->all_requests ) {
        return basecamp_ai::camp_board_status_bark( camp->get_camp_requests() );
    }
    if( !parsed && !question_about_work( line ) ) {
        return std::nullopt;
    }
    if( const auto *request = requested( *camp, line ) ) {
        return receipt( *camp, *request );
    }
    return std::nullopt;
}

std::string resolve( const std::string &family, const std::string &verb )
{
    if( family == "camp_request" && verb == "craft" ) {
        return "camp_craft";
    }
    if( ( family == "camp_status" || family == "camp_review" ) && verb == "C1" ) {
        return family;
    }
    if( family == "open" && ( verb == "orders" || verb == "more" ) ) {
        return verb;
    }
    const auto valid = [&]( const auto & group ) {
        return std::any_of( std::begin( group ), std::end( group ), [&]( const action & a ) {
            return in_family( a, family ) && verb == a.verb;
        } );
    };
    return valid( personal ) || valid( orders ) || valid( tasks ) || valid( queries ) ? verb : "";
}

std::vector<std::string> available( dialogue &d, const talk_topic &topic, const std::string &line )
{
    const options allowed = collect( d, topic );
    std::vector<std::string> ids;
    for( const auto &entry : allowed ) {
        ids.push_back( entry.first );
    }
    if( contains( allowed, orders ) ) {
        ids.emplace_back( "orders" );
    }
    if( contains( allowed, personal ) ) {
        ids.emplace_back( "more" );
    }
    if( !line.empty() && allowed.count( "duties" ) ) {
        npc &who = *d.actor( true )->get_npc();
        if( camp_status( who, line ) ) {
            ids.emplace_back( "camp_status" );
        }
        if( const auto *request = requested( *authorized_camp( who ), line ) ) {
            if( can_review( *request, line ) ) {
                ids.emplace_back( "camp_review" );
            }
        }
        if( craft_order( line ) ) {
            ids.emplace_back( "camp_craft" );
        }
    }
    return ids;
}

std::string prompt( dialogue &d, const talk_topic &topic, const std::string &line )
{
    const options allowed = collect( d, topic );
    if( allowed.empty() ) {
        return {};
    }
    npc &who = *d.actor( true )->get_npc();
    std::ostringstream out;
    out << "\nActions are proposals. Never claim completion. For a request to choose, "
           "append |open|VERB with exactly one of:";
    for( const auto &entry : allowed ) {
        if( in_family( *entry.second.definition, "open" ) ) {
            out << ' ' << entry.first;
        }
    }
    out << ". give_use lets you try their item, hold stores it, care is treatment by them.";
    if( allowed.count( "work" ) ) {
        out << "\nQuestions only: |read|nearby for a visible item, |read|own_pack for your own item, "
               "|read|work for your activity or last obstacle. Don't fetch or change anything."
               " Let the game give the result. Your current state: " << who.get_current_status() << ".";
        if( !question_about_work( line ) ) {
            out << "\nOnly for a clear order to you now, use |order|VERB with one of:";
            for( const auto &entry : allowed ) {
                if( in_family( *entry.second.definition, "order" ) ) {
                    out << ' ' << entry.first;
                }
            }
            out << ". For permanent instructions open duties or rules instead.";
        }
    }
    if( allowed.count( "duties" ) ) {
        if( camp_status( who, line ) ) {
            out << "\nFor the camp request they asked about, append |camp_status|C1 to check its status.";
        }
        if( const auto *request = requested( *authorized_camp( who ), line ) ) {
            if( can_review( *request, line ) ) {
                out << "\nTo review starting this one request append |camp_review|C1.";
            }
        }
        if( craft_order( line ) ) {
            out << "\nFor an explicit camp crafting order append |camp_request|craft. "
                   "Ask if they mean personal crafting when unclear.";
        }
    }
    out << '\n';
    return out.str();
}

void edit_duties( npc &who, const std::string &line )
{
    const std::string input = plain_words( line );
    static const std::regex amount( R"(\b(?:priority|to) ([0-9]{1,5})\b)" );
    std::smatch m;
    const bool propose = std::regex_search( input, m, amount );
    const int proposed = propose ? std::stoi( m[1].str() ) : 0;
    const auto requested = input.empty() ? std::nullopt : requested_duty( who, input );
    bool first = true;
    while( true ) {
        uilist menu;
        menu.text = string_format( _( "%s — assign job priority (0 to disable)" ), who.get_name() );
        menu.addentry( 0, true, 'C', _( "Clear all priorities" ) );
        menu.addentry( 1, true, 'S', _( "Set all priorities" ) );
        const auto jobs = who.job.get_prioritised_vector();
        int focus = -1;
        for( size_t i = 0; i < jobs.size(); ++i ) {
            const int index = static_cast<int>( i ) + 2;
            const std::string label = player_activity( jobs[i] ).get_verb().translated();
            const int priority = who.job.get_priority_of_job( jobs[i] );
            if( first && requested && jobs[i] == *requested ) {
                focus = index;
            }
            menu.addentry( index, true, MENU_AUTOASSIGN,
                           string_format( _( "%1$s — %2$d" ), label, priority ) );
        }
        if( focus >= 2 ) {
            menu.selected = focus;
        }
        menu.query();
        first = false;
        int priority = 0;
        if( menu.ret == 0 ) {
            who.job.clear_all_priorities();
        } else if( menu.ret == 1 ) {
            if( query_int( priority, false, _( "Priority for all jobs " ) ) ) {
                who.job.set_all_priorities( priority );
            }
        } else if( menu.ret >= 2 && static_cast<size_t>( menu.ret - 2 ) < jobs.size() ) {
            const activity_id &job = jobs[menu.ret - 2];
            const int current = who.job.get_priority_of_job( job );
            priority = menu.ret == focus && propose ? proposed : current;
            if( query_int( priority, true, _( "Priority for %1$s (currently %2$d)" ),
                           player_activity( job ).get_verb(), current ) ) {
                who.job.set_task_priority( job, priority );
            }
        } else {
            break;
        }
    }
}

outcome run( dialogue &d, const talk_topic &topic, const std::string &id, const std::string &line,
             const confirmation &confirm )
{
    if( id.empty() ) {
        return {};
    }
    const options allowed = collect( d, topic );
    const auto review = [&]( const std::string &label ) {
        return confirm ? confirm( label ) : query_yn( label );
    };
    if( id == "orders" && contains( allowed, orders ) ) {
        return run( d, topic, pick( allowed, orders, _( "Orders" ) ), {}, confirm );
    }
    if( id == "more" && contains( allowed, personal ) ) {
        return run( d, topic, pick( allowed, personal, _( "More actions" ) ), {}, confirm );
    }
    if( allowed.count( "duties" ) && !line.empty() &&
        ( id == "camp_craft" || id == "camp_status" || id == "camp_review" ) ) {
        return { std::nullopt, camp_action( *d.actor( true )->get_npc(), id, line, review ) };
    }
    const auto entry = allowed.find( id );
    if( entry == allowed.end() ) {
        return { std::nullopt, _( "That option isn't available now." ) };
    }
    npc &who = *d.actor( true )->get_npc();
    if( id == "work" ) {
        return { std::nullopt, work_report( who, line ) };
    }
    if( id == "nearby" || id == "own_pack" ) {
        return { std::nullopt, find_item( who, line, id == "own_pack" ).value_or(
                     _( "I can't check that from here." ) ) };
    }
    if( id == "care" ) {
        use_item_on( who );
        return {};
    }
    if( id == "trade" ) {
        if( npc_trading::trade( who.get_trade_delegate(), 0, _( "Trade" ) ) ) {
            remember_event( who, "Trade completed." );
            return { std::nullopt, _( "Trade completed." ) };
        }
        return {};
    }
    if( id == "duties" ) {
        edit_duties( who, line );
        return {};
    }
    const option &chosen = entry->second;
    const bool order = in_family( *chosen.definition, "order" );
    if( order && !line.empty() && question_about_work( line ) ) {
        return { std::nullopt, work_report( who, line ) };
    }
    // A provider can suggest a task, never replace current work or broaden
    // "that pile" into an area-wide activity without showing the actual scope.
    const auto consequences = chosen.response.get_consequences( d );
    if( ( order && ( !line.empty() || who.activity || who.get_suspended_task() ) ) ||
        id == "stop" || id == "drop_unused" ||
        consequences.count( dialogue_consequence::hostile ) ||
        consequences.count( dialogue_consequence::helpless ) ) {
        if( !review( string_format( _( "%1$s — %2$s? This may interrupt existing work." ),
                                    who.get_name(), _( chosen.definition->label ) ) ) ) {
            return {};
        }
        if( !collect( d, topic ).count( id ) ) {
            return { std::nullopt, _( "That option changed. Ask again." ) };
        }
    }
    const talk_topic next = d.apply_response( talk_topic( chosen.source ), chosen.response, true );
    if( ( id == "give_use" || id == "hold" ) && next.id == "TALK_FRIEND" ) {
        return { std::nullopt, std::exchange( d.reason, std::string() ) };
    }
    if( ( id == "abilities" || id == "pickup" ) && next.id == "TALK_FRIEND" ) {
        return {};
    }
    if( id == "rules" && next.id == "TALK_DONE" ) {
        return {};
    }
    if( next.id == "TALK_DONE" && chosen.source == "TALK_ACTIVITIES" && id != "stop" &&
        !who.activity && !who.has_destination_activity() ) {
        return { std::nullopt, _( "No new activity started." ) };
    }
    return { next, {} };
}

} // namespace npc_chat::actions
