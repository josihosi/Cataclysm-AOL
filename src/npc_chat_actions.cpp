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
#include "bodypart.h"
#include "calendar.h"
#include "cata_scope_helpers.h"
#include "cata_utility.h"
#include "clzones.h"
#include "effect.h"
#include "line.h"
#include "llm_intent.h"
#include "math_parser_diag_value.h"
#include "npc.h"
#include "npc_chat.h"
#include "npctrade.h"
#include "output.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "radio_meeting.h"
#include "spoken_quantity.h"
#include "string_formatter.h"
#include "talker.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"

namespace npc_chat::actions
{
namespace
{
static const efftype_id effect_bandaged( "bandaged" );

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
    static const std::regex sorting( R"(\bsort(?:s|ed|ing)?\b(?! of\b))" );
    std::optional<activity_id> result;
    for( const activity_id &job : who.job.get_prioritised_vector() ) {
        const std::string label = plain_words( player_activity( job ).get_verb().translated() );
        if( ( !label.empty() && words.find( " " + label + " " ) != std::string::npos ) ||
            ( job.str() == "ACT_MOVE_LOOT" && std::regex_search( words, sorting ) ) ) {
            if( result ) {
                return std::nullopt;
            }
            result = job;
        }
    }
    return result;
}

bool mentions_priority( const std::string &input )
{
    static const std::regex priority( R"(\bpriorit(?:y|ies)\b)" );
    return std::regex_search( input, priority );
}

bool asks_priority( const std::string &line )
{
    // "Could we change the priority?" requests an edit, unlike "Did it change?".
    static const std::regex edit(
        R"(^(?:can|could) we (?:please )?(?:set|change|adjust|raise|lower) )" );
    // A player can explain a change of mind before asking for the actual value.
    const auto question = line.find( '?' );
    const auto end = question == std::string::npos ? std::string::npos :
                     line.find_last_of( ".!", question );
    const std::string input = plain_words( end == std::string::npos ? line : line.substr( end + 1 ) );
    return question_about_work( input ) && mentions_priority( input ) &&
           !std::regex_search( input, edit );
}

std::optional<int> priority_hint( const std::string &input )
{
    // A suggestion for a single focused row. The player still edits the number.
    static const std::regex amount( R"(\b(?:priority|to) ([0-9]{1,5})\b)" );
    static const std::regex word( R"(\b(?:priority|to) ([a-z]+)(?:,? please)?[.,!?]*$)" );
    std::smatch m;
    if( std::regex_search( input, m, amount ) ) {
        return std::stoi( m[1].str() );
    }
    if( std::regex_search( input, m, word ) ) {
        const std::string value = m[1];
        const int count = parse_spoken_count_word( value );
        if( count > 0 || value == "zero" ) {
            return count;
        }
    }
    return std::nullopt;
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
        // Guard duty, patrol, travel and following are mission or attitude
        // states. They do not require a player_activity to be in progress.
        if( who.is_guarding() || who.is_following() || who.is_travelling() ) {
            return string_format( _( "Current status — %s." ), who.get_current_status() );
        }
        return _( "I'm between tasks." );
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

// Keep the initial inspection and the later read on the same noun. In
// "What about the coat? Is it in your pack?" the second question sets
// the scope, but only the first one names the object.
std::string inspection_text( const std::string &line )
{
    const size_t end = line.find( '?' );
    const std::string text = plain_words( line.substr( 0, end ) );
    if( end != std::string::npos && end + 1 < line.size() ) {
        static const std::regex subject( R"(^(?:and,? )?(?:what|how) about (.{1,80})$)" );
        static const std::regex carried(
            R"(^(?:do you (?:still )?have it|is it) (?:in your (?:own )?(?:bag|pack|inventory)|on you)(?: (?:right )?now)?$)" );
        std::smatch noun;
        if( std::regex_match( text, noun, subject ) &&
            std::regex_match( plain_words( line.substr( end + 1 ) ), carried ) ) {
            return "do you have " + noun[1].str() + " in your pack";
        }
    }
    static const std::regex now( R"(,? (?:right )?now[.!]?$)" );
    return std::regex_replace( text, now, "" );
}

std::optional<std::string> find_item( npc &who, const std::string &line, bool pack,
                                      bool require_match = false )
{
    if( !who.is_player_ally() || !who.is_active() || who.is_enemy() ) {
        return std::nullopt;
    }
    const std::string input = inspection_text( line );
    static const std::regex prefix(
        R"(^(?:(?:please|hey) )?(?:(?:do|did|can|could|have|are) you (?:still )?(?:see|seen|spot|notice|have|got|carry|carrying|holding|wearing|check your (?:own )?(?:bag|pack|inventory) for|find|find any)|is there|are there|where is|where s|where are|got|any)(?: an?| any| some| the| my)? )" );
    static const std::regex suffix(
        R"( (?:in (?:your|the) (?:pack|bag|inventory)|on you|here|nearby|(?:lying |sitting )?around(?: here)?|anywhere|or (?:just )?(?:wearing|carrying|holding) it(?: for me)?)$)" );
    // A model can propose a lookup for a whole anecdote. Don't treat an
    // unparsed sentence as an item name and tell the player it is absent.
    if( !std::regex_search( input, prefix ) ) {
        if( require_match ) {
            return std::nullopt;
        }
        return _( "Which item do you mean?" );
    }
    const std::string query = std::regex_replace( std::regex_replace( input, prefix, "" ), suffix, "" );
    if( query.empty() || query == "one" || query == "it" || query == "any" ||
        query == "anything" || query == "something" ) {
        if( require_match ) {
            return std::nullopt;
        }
        return _( "Which item do you mean?" );
    }
    const std::string key = " " + query + " ";
    const auto sightings = llm_intent::item_sightings( who, pack );
    const llm_intent::item_sighting *match = nullptr;
    for( const auto &item : sightings ) {
        const std::string name = " " + plain_words( item.name ) + " ";
        if( item.name.empty() || ( name.find( key ) == std::string::npos &&
                                   ( require_match || key.find( name ) == std::string::npos ) ) ) {
            continue;
        }
        if( match && ( match->name != item.name || match->dx != item.dx || match->dy != item.dy ||
                       match->worn != item.worn ) ) {
            return _( "There are several possibilities. Which one?" );
        }
        match = &item;
    }
    if( !match ) {
        // An explicitly named pack warrants a negative answer after a trade.
        // Leave unqualified idioms such as "Do you have a minute?" alone.
        static const std::regex explicit_pack(
            R"((?: in your (?:bag|pack|inventory)$| check your (?:own )?(?:bag|pack|inventory) for ))" );
        if( require_match && !( pack && std::regex_search( input, explicit_pack ) ) ) {
            // A companion may have agreed to hold an item without ever
            // receiving it. Reuse the game's goods vocabulary for physical
            // questions, leaving "carrying the weight of the world" alone.
            static const std::regex holding(
                R"(\bare you (?:still )?(?:holding|carrying|wearing) (?:the|my|an?) )" );
            if( !pack || !std::regex_search( input, holding ) ||
                !radio_meeting::parse_goods( ";1 " + query ) ) {
                return std::nullopt;
            }
        }
        return pack ? _( "I don't see that in my things." ) : _( "I don't see that around here." );
    }
    if( pack ) {
        return match->worn ? string_format( _( "I'm wearing the %s." ), match->name ) :
               string_format( _( "I've got the %s with me." ), match->name );
    }
    if( match->dx == 0 && match->dy == 0 ) {
        return string_format( _( "I can see the %s right here." ), match->name );
    }
    return string_format( _( "I can see the %1$s to my %2$s." ), match->name,
                          direction_name( direction_from( point( match->dx, match->dy ) ) ) );
}

bool asks_about_order( const std::string &line )
{
    const std::string input = plain_words( line );
    static const std::regex subject( R"(\b(?:orders?|requests?)\b)" );
    static const std::regex progress(
        R"(\b(?:status|going|coming along|doing|happened|holding up|blocked|started|finished|pending)\b)" );
    static const std::regex numbered(
        R"(\b(?:order|request) +(?:(?:number|id) +)?(?:[0-9]+|one|two|three|four|five|six|seven|eight|nine|ten)\b)" );
    return question_about_work( line ) && input.compare( 0, 8, "what if " ) != 0 &&
           std::regex_search( input, subject ) &&
           ( std::regex_search( input, progress ) || std::regex_search( input, numbered ) );
}

std::optional<basecamp_ai::parsed_camp_request_reference> reference( const std::string &line )
{
    // Allow ordinary follow-up questions like "How's order 17 coming along?".
    const std::string input = plain_words( line );
    static const std::regex number( R"(\b([0-9]+)\b)" );
    std::smatch m;
    if( std::regex_search( input, m, number ) ) {
        // "order for 2 bandages" contains a quantity, not an order ID.
        static const std::regex label( R"(\b(?:order|request|job) +(?:number +|id +)?$)" );
        if( asks_about_order( line ) && !std::regex_search( m.prefix().str(), label ) ) {
            return std::nullopt;
        }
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
    // These are read-only paraphrases. Never infer approval from a name.
    if( asks_about_order( line ) ) {
        static const std::regex several( R"(\b(?:and|or)\b)" );
        if( std::regex_search( input, several ) ) {
            return std::nullopt;
        }
        static const std::regex spoken( R"(\b(?:order|request) (?:number )?([a-z]+)\b)" );
        if( std::regex_search( input, m, spoken ) ) {
            const int id = parse_spoken_count_word( m[1].str() );
            if( id > 0 ) {
                return basecamp_ai::parse_heard_camp_status_query( "status of " + std::to_string( id ) );
            }
        }
        static const std::regex named(
            R"(\b(?:order|request) for (.+?)(?: coming along| going| doing| now)?[.]*$)" );
        static const std::regex by_item(
            R"(\b(?:that|our|the|my) ([a-z -]+?) (?:order|request)(?: coming along| going| doing| now)?[.]*$)" );
        if( std::regex_search( input, m, named ) || std::regex_search( input, m, by_item ) ) {
            return basecamp_ai::parse_heard_camp_status_query( "status of " + m[1].str() );
        }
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

bool asks_to_review( const std::string &line )
{
    const std::string input = plain_words( line );
    static const std::regex approve(
        R"(^(?:please )?(?:retry|start|approve|try again|go ahead with)\b)" );
    return line.find( '?' ) == std::string::npos && std::regex_search( input, approve );
}

bool can_review( const camp_llm_request &request, const std::string &line )
{
    return ( request.status == "blocked" || request.status == "awaiting_approval" ) &&
           asks_to_review( line );
}

std::string craft_phrase( const std::string &line )
{
    // Reuse the camp's quantity and recipe parser for a complete explicit
    // request. The same phrase drives the review and the confirmed action.
    static const std::regex order(
        R"((?:^|[.!]\s+)(?:please )?(?:place|put in) (?:a |the )?camp order for ([^.!?"]+)[.!]?$)",
        std::regex::icase );
    std::smatch m;
    return std::regex_search( line, m, order ) ? "craft " + m[1].str() : line;
}

std::optional<basecamp_ai::parsed_camp_craft_order> craft_order( const std::string &line )
{
    // Ambiguous feasibility questions cannot place an order. The existing
    // heard command parser owns supported quantities and recipe text.
    if( question_about_work( line ) || line.find_first_of( "?|=" ) != std::string::npos ) {
        return std::nullopt;
    }
    return basecamp_ai::parse_heard_camp_craft_order( craft_phrase( line ) );
}

// Keep discussion of the camp queue out of personal work and rule menus.
// This only narrows a typed request. Buttons still expose the full list.
bool camp_order_context( const std::string &line )
{
    const std::string input = plain_words( line );
    static const std::regex subject(
        R"(\b(?:camp (?:orders?|requests?)|(?:approve|retry|start|cancel) (?:the |our )?(?:order|request)|)"
        R"((?:craft|make) .+ for (?:the |our )?camp)\b)" );
    static const std::regex feasibility( R"(^(?:can|could) we (?:craft|make) .+\bif\b)" );
    return asks_about_order( line ) || std::regex_search( input, subject ) ||
           std::regex_search( input, feasibility );
}

std::string camp_instructions( npc &who, const std::string &line )
{
    std::ostringstream out;
    out << "\nPersonal crafting is separate from camp orders. Never open a personal picker "
        "for a camp order or a question about feasibility.";
    if( camp_status( who, line ) ) {
        out << "\nA camp report matches their question. Say you'll check and append "
            "|camp_status|C1. Let the game supply the report. Your own activity is unrelated. "
            "C1 is a private token. Never say it aloud.";
    } else if( asks_about_order( line ) ) {
        out << "\nAsk for a single order number. Do not guess its status or check your own work.";
    }
    if( const auto *request = requested( *authorized_camp( who ), line ) ) {
        if( can_review( *request, line ) ) {
            out << "\nThe camp has this request on file. They can review "
                << ( request->status == "blocked" ? "retrying" : "starting" )
                << " it now. Point them to the review and append |camp_review|C1. "
                "C1 is a private token, never its number. The game asks for confirmation here.";
        }
    }
    if( craft_order( line ) ) {
        out << "\nFor an explicit camp order, request confirmation with |camp_request|craft. "
            "If you can't tell whether this is for camp or just for you, ask which, without a suffix.";
    }
    out << '\n';
    return out.str();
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
                          _( "Request crafting %1$d × %2$s at %3$s? Work may start immediately." ),
                          order->count, order->item_query, camp->camp_name() ) ) ) {
            return {};
        }
        if( authorized_camp( who ) != camp ) {
            return _( "The camp assignment changed." );
        }
        const auto &requests = camp->get_camp_requests();
        const int before = requests.empty() ? 0 : requests.back().request_id;
        if( camp->handle_heard_camp_request( who, craft_phrase( line ) ) &&
            !requests.empty() &&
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

std::string inspection_target( const std::string &line )
{
    const std::string text = inspection_text( line );
    // Ambient check-ins and requests for work go through ordinary speech.
    static const std::regex other(
        R"(\b(work|jobs?|quests?|missions?|orders?|camp|news|time|plans?|advice|questions?|people|survivors?|friends?|anyone|someone|you|we|they|he|she)\b)" );
    const auto you = text.find( " you " );
    if( std::regex_search( you == std::string::npos ? text : text.substr( you + 5 ), other ) ) {
        return {};
    }
    static const std::regex pack( R"(^(?:(?:please|hey) )?(?:(?:do|did) you (?:still )?have|(?:have you )?got|are you (?:still )?(?:carrying|holding|wearing)|(?:can|could) you check your (?:own )?(?:bag|pack|inventory) for) )" );
    static const std::regex nearby( R"(^(?:(?:please|hey) )?(?:(?:do|did|can|could|have) you (?:see|seen|spot|notice)|is there|are there|where is|where s|where are) )" );
    if( std::regex_search( text, pack ) ) {
        return "own_pack";
    }
    if( std::regex_search( text, nearby ) ) {
        return "nearby";
    }
    return {};
}

} // namespace

std::optional<std::string> inspect( npc &who, const std::string &line )
{
    const std::string target = inspection_target( line );
    return target.empty() ? std::nullopt : find_item( who, line, target == "own_pack" );
}

std::string factual_check( dialogue &d, const talk_topic &topic, const std::string &line )
{
    const std::string target = inspection_target( line );
    const bool priority = asks_priority( line );
    if( target.empty() && !priority ) {
        return {};
    }
    const options allowed = collect( d, topic );
    if( priority && allowed.count( "work" ) && allowed.count( "duties" ) &&
        requested_duty( *d.actor( true )->get_npc(), plain_words( line ) ) ) {
        return "work";
    }
    if( target.empty() || !allowed.count( target ) ) {
        return {};
    }
    // Only a known item or an explicit pack check merits a factual interruption.
    npc &who = *d.actor( true )->get_npc();
    return find_item( who, line, target == "own_pack", true ) ? target : std::string();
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
    if( !parsed && !asks_about_order( line ) ) {
        return std::nullopt;
    }
    if( const auto *request = requested( *camp, line ) ) {
        return receipt( *camp, *request );
    }
    return std::nullopt;
}

std::optional<std::string> camp_answer( npc &who, const std::string &line )
{
    const auto report = camp_status( who, line );
    if( !report && authorized_camp( who ) && asks_about_order( line ) ) {
        return _( "Which camp order? Please give me one request number." );
    }
    return report;
}

std::optional<std::string> radio_camp_answer( npc &who, const std::string &line )
{
    // Do not let a spoken acknowledgement imply an order was changed.
    static const std::regex subject( R"(\b(?:orders?|requests?)\b)" );
    if( !authorized_camp( who ) ) {
        return std::nullopt;
    }
    if( craft_order( line ) ||
        ( asks_to_review( line ) && std::regex_search( plain_words( line ), subject ) ) ) {
        return _( "I can check camp orders over the radio. Come see me in person to make changes." );
    }
    return camp_answer( who, line );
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
        if( camp_order_context( line ) ) {
            ids.clear();
        }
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
    if( allowed.count( "duties" ) && camp_order_context( line ) ) {
        return camp_instructions( who, line );
    }
    std::ostringstream out;
    if( allowed.count( "duties" ) ) {
        const std::string input = plain_words( line );
        if( mentions_priority( input ) && requested_duty( who, input ) ) {
            out << "\nUse |read|work to check a current priority. For a request to change it now, "
                "append |open|duties. Only the player can save a change. For speculation, just talk.";
            if( const auto hint = priority_hint( input ) ) {
                out << " Suggested priority " << *hint << " is unconfirmed.";
            }
            return out.str();
        }
    }
    out << "\nProposing an action does not complete it. For a clear request to choose "
        "something now, append |open|VERB with exactly one of:";
    for( const auto &entry : allowed ) {
        if( in_family( *entry.second.definition, "open" ) ) {
            out << ' ' << entry.first;
        }
    }
    out << ". Questions about possibilities, quotations and requests not to act do not open menus.";
    if( contains( allowed, orders ) ) {
        out << "\nIf they want to see the list of orders they can give you, append |open|orders. "
            "Reserve that for showing the list, never a request to do a specific task.";
    }
    if( allowed.count( "leave_group" ) ) {
        out << "\nIf they explicitly ask to discuss parting ways, use |open|more. "
            "The player must select that conversation. Never decide to leave for them.";
    }
    if( allowed.count( "give_use" ) ) {
        out << "\n|open|give_use means you use or wear an item they give you.";
    }
    if( allowed.count( "hold" ) ) {
        out << "\n|open|hold means you carry something for them. Wait for them to ask you.";
    }
    if( allowed.count( "care" ) ) {
        out << "\n|open|care means the player uses an item on you, e.g. 'let me treat you'.";
        // The picker can be cancelled and first aid takes time. Report only
        // what the NPC can feel now, without inferring who applied it.
        if( who.has_effect( effect_bandaged ) ) {
            for( const bodypart_id &part : who.get_all_body_parts() ) {
                if( who.has_effect( effect_bandaged, part ) ) {
                    out << "\nCurrently bandaged: " << body_part_name( part ) << ".";
                }
            }
        }
    }
    if( allowed.count( "rules" ) ) {
        out << "\n|open|rules edits follower behavior. When following them, you currently "
            << ( who.rules.has_flag( ally_rule::follow_close ) ? "stay close." : "give them room." );
    }
    if( allowed.count( "equipment" ) ) {
        out << "\nA request to lend or share gear for free goes to |open|equipment. Reserve trade for barter.";
    }
    if( allowed.count( "report" ) ) {
        out << "\nWhen they want to report back to you, ask for their news and append |open|report.";
    }
    if( allowed.count( "missions" ) ) {
        out << "\nTo review the jobs already assigned to them, append |open|missions.";
    }
    if( allowed.count( "craft" ) ) {
        out << "\nTo make something personally, use |open|craft so the player can pick a recipe.";
    }
    if( allowed.count( "stop" ) ) {
        out << "\nTo stop current work use |open|stop. Wait for confirmation.";
        if( who.activity ) {
            out << " Your present activity is " << who.get_current_activity()
                << ". This is current even if you previously said you would stop.";
        }
    }
    if( allowed.count( "work" ) ) {
        out << "\nQuestions only: |read|nearby for a visible item, |read|own_pack for your own item, "
               "|read|work for your personal activity or last obstacle. Don't fetch or change anything."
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
        out << camp_instructions( who, line );
    }
    out << '\n';
    return out.str();
}

void edit_duties( npc &who, const std::string &line )
{
    const std::string input = plain_words( line );
    const auto proposed = priority_hint( input );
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
            priority = menu.ret == focus ? proposed.value_or( current ) : current;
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
        // A camp order and this listener's activity can be unrelated.
        if( allowed.count( "duties" ) ) {
            if( const auto answer = camp_answer( who, line ) ) {
                return { std::nullopt, *answer };
            }
            if( asks_priority( line ) ) {
                if( const auto duty = requested_duty( who, plain_words( line ) ) ) {
                    // Report what the player actually selected. A spoken number
                    // or a dismissed picker is no evidence of a change.
                    return { std::nullopt, string_format( _( "%1$s — priority %2$d. %3$s" ),
                                                          player_activity( *duty ).get_verb().translated(),
                                                          who.job.get_priority_of_job( *duty ), work_report( who, line ) ) };
                }
            }
        }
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
        std::string label = string_format( _( "%1$s — %2$s? This may interrupt existing work." ),
                                           who.get_name(), _( chosen.definition->label ) );
        if( id == "stop" && who.assigned_camp && who.activity ) {
            const int priority = who.job.get_priority_of_job( who.activity.id() );
            if( priority > 0 ) {
                label = string_format( _( "%1$s — stop current activity? This duty stays at priority %2$d "
                                          "and may restart." ), who.get_name(), priority );
            }
        }
        if( !review( label ) ) {
            return {};
        }
        if( !collect( d, topic ).count( id ) ) {
            return { std::nullopt, _( "That option changed. Ask again." ) };
        }
    }
    const bool stopping = id == "stop" && who.activity;
    const bool stayed_close = id == "rules" && who.rules.has_flag( ally_rule::follow_close );
    const talk_topic next = d.apply_response( talk_topic( chosen.source ), chosen.response, true );
    if( id == "rules" && stayed_close != who.rules.has_flag( ally_rule::follow_close ) ) {
        // The player can browse, undo a change or edit a different follower.
        // Only a change to this speaker's effective instructions counts.
        remember_event( who, stayed_close ?
                        "The player changed how you follow them, from staying close to giving them more room." :
                        "The player changed how you follow them, from giving them room to staying close." );
    }
    if( stopping && !who.activity && !who.has_destination_activity() ) {
        // A spoken intention precedes review. Only the native interruption is a fact.
        remember_event( who, "You stopped your activity at the player's request before finishing it." );
    }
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
