#include "npc_chat.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>

#include "avatar.h"
#include "calendar.h"
#include "cata_imgui.h"
#include "cata_scope_helpers.h"
#include "character_id.h"
#include "dialogue_imgui.h"
#include "do_turn.h"
#include "game.h"
#include "imgui/imgui.h"
#include "imgui/imgui_stdlib.h"
#include "input_context.h"
#include "json.h"
#include "line.h"
#include "llm_prompt_sections.h"
#include "mission.h"
#include "npc.h"
#include "npctrade.h"
#include "output.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "semantic_surface.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

namespace npc_chat
{
namespace
{
std::string trim( const std::string &text )
{
    const size_t begin = text.find_first_not_of( " \t\r\n" );
    return begin == std::string::npos ? "" :
           text.substr( begin, text.find_last_not_of( " \t\r\n" ) - begin + 1 );
}

std::string words( const std::string &text )
{
    std::string out;
    for( unsigned char c : text ) {
        if( std::isalnum( c ) ) {
            out += std::tolower( c );
        } else if( c != '\'' && !out.empty() && out.back() != ' ' ) {
            out += ' ';
        }
    }
    return trim( out );
}

bool enabled_choice( const dialogue &d, size_t i )
{
    const talk_response &r = d.responses[i];
    return !r.ignore_conditionals && ( !d.response_condition_exists[i] ||
                                       d.response_condition_eval[i] ) && ( !r.condition || r.condition( d ) );
}

bool starts( const std::string &s, const char *prefix )
{
    return s.rfind( prefix, 0 ) == 0;
}

bool has( const std::vector<choice> &allowed, const std::string &intent )
{
    return std::any_of( allowed.begin(), allowed.end(), [&]( const choice & c ) {
        return c.intent == intent;
    } );
}

bool declines_work( const std::string &lower )
{
    // Keep an undecided player's offer. Only a clear refusal by the player
    // can dismiss it. The actor's response is never a decision on their behalf.
    static const std::regex refusal(
        R"(^(no thanks|no thank you|i (decline|refuse)|i('m| am) turning down (this|that|the) (job|quest)|)"
        R"(i (can't|cannot|won't) take (this|that|the) (job|quest))$)" );
    if( lower.find_first_of( "?\"" ) != std::string::npos ) {
        return false;
    }
    return std::regex_match( lower.substr( 0, lower.find_first_of( ".!" ) ), refusal );
}

std::string named_intent( const talk_response &r )
{
    const auto &effect = r.success.single_effect;
    const auto &next = r.success.next_topic.id;
    if( effect == "start_trade" ) {
        return "trade";
    }
    if( effect == "player_weapon_drop" ) {
        return "drop";
    }
    if( effect == "player_weapon_away" ) {
        return "stow";
    }
    if( effect == "start_mugging" ) {
        return "surrender";
    }
    if( effect == "stranger_neutral" ) {
        return r.trial.type == TALK_TRIAL_PERSUADE ? "reassure" : "refuse";
    }
    if( effect == "drop_weapon" ) {
        return "disarm";
    }
    if( effect == "flee" ) {
        return "threaten";
    }
    if( next == "TALK_SUGGEST_FOLLOW" ) {
        return "recruit";
    }
    if( next == "TALK_MISSION_LIST" || next == "TALK_MISSION_OFFER" ) {
        return "offer";
    }
    if( next == "TALK_DESCRIBE_MISSION" ) {
        return "occupation";
    }
    if( next == "TALK_FRIEND_CONVERSATION" || next == "TALK_CONVERSATION_DANGER" ) {
        return "history";
    }
    return {};
}

// Consequential choices require the player's own unambiguous words. The model
// can interpret a request to talk about something, never consent on their behalf.
const std::map<std::string, std::vector<std::string>> &phrases()
{
    static const std::map<std::string, std::vector<std::string>> commands = {
        { "drop", { "i drop my weapon", "drop my weapon", "i put my weapon down" } },
        { "stow", { "i stow my weapon", "stow my weapon", "i put away my weapon" } },
        { "surrender", { "i surrender", "i put my hands up", "i raise my hands" } },
        { "reassure", { "i wont hurt you", "i am not going to hurt you", "calm down" } },
        { "refuse", { "i refuse", "back off" } },
        { "disarm", { "drop your weapon" } },
        { "threaten", { "get out of here or ill kill you" } },
        { "trade", { "trade", "lets trade", "can we trade", "want to trade", "show me your wares" } },
        { "offer", { "any work", "can i help", "got any work", "any quests", "what do you need" } },
        { "recruit", { "join me", "come with me", "lets travel together", "will you join me" } },
        { "history", { "your story", "tell me your story", "whats your story", "history" } },
        { "occupation", { "what are you doing" } }
    };
    return commands;
}
} // namespace

bool local_backend( const std::string &backend, const std::string &url, const std::string &model )
{
    static const std::regex loopback( R"(http://(127\.0\.0\.1|localhost|\[::1\])(:[0-9]+)?/?)" );
    if( backend == "openvino" ) {
        // OpenVINO takes a local model directory, never trust an endpoint as one.
        return url.find( "://" ) == std::string::npos && !starts( url, "//" ) && !starts( url, "\\\\" );
    }
    return ( backend == "ollama" && !model.empty() &&
             words( model ).find( "cloud" ) == std::string::npos &&
             ( url.empty() || std::regex_match( url, loopback ) ) );
}

bool random_actor( const npc &who )
{
    return who.idz.is_null() && who.get_unique_id().empty() && !who.is_hallucination() &&
           !who.has_trait( trait_id( "NPC_STATIC_NPC" ) ) && who.getID().is_valid();
}

route select_route( const npc &who, const std::string &topic )
{
    if( !random_actor( who ) ) {
        return route::native;
    }
    if( topic == "TALK_ALLY_SOCIAL" ) {
        return route::social;
    }
    if( who.is_player_ally() || who.assigned_camp || who.is_leader() ) {
        return route::native;
    }
    if( topic == "TALK_STRANGER_AGGRESSIVE" || topic == "TALK_STRANGER_SCARED" ||
        topic == "TALK_STRANGER_WARY" || topic == "TALK_MUG" ) {
        return route::tense;
    }
    if( topic == "TALK_STRANGER_NEUTRAL" || topic == "TALK_STRANGER_FRIENDLY" ||
        topic == "TALK_SHELTER" ||
        topic == "TALK_MISSION_DESCRIBE_URGENT" || topic == "TALK_MISSION_INQUIRE" ) {
        return route::stranger;
    }
    return route::native;
}

const std::string &portrait( const npc &who )
{
    static const auto faces = [] {
        std::array<std::string, 40> result;
        std::ifstream in( std::filesystem::u8path( PATH_INFO::datadir() ) / "llm_prompts/npc_faces.txt" );
        std::string row;
        size_t rows = 0;
        while( std::getline( in, row ) )
        {
            if( !row.empty() && row.back() == '\r' ) {
                row.pop_back();
            }
            if( row.size() == 28 && row.front() == '|' && rows < 480 ) {
                result[rows / 12] += ( rows % 12 ? "\n" : "" ) + row;
                ++rows;
            }
        }
        return rows == 480 ? result : std::array<std::string, 40>{};
    }();
    const unsigned id = who.getID().get_value();
    return faces[( who.male ? 0 : 20 ) + id % 20];
}

std::string memory_key( const npc &who, bool local )
{
    return std::to_string( get_avatar().getID().get_value() ) + ":in_person:" +
           std::to_string( who.getID().get_value() ) + ( local ? "" : ":hosted" );
}

void remember_event( const npc &who, const std::string &fact )
{
    // Only completed engine events with public, non-narrative descriptions cross scopes.
    radio_memory::append_meeting_event( memory_key( who ), fact );
    radio_memory::append_meeting_event( memory_key( who, false ), fact );
}

std::string local_actor_card( dialogue &d )
{
    // Use the same conditioned story roots as the history menu. No traversal
    // of later dialogue, and no card records in the distributed game data.
    d.gen_responses( talk_topic( "TALK_FRIEND_CONVERSATION" ) );
    for( size_t i = 0; i < d.responses.size(); ++i ) {
        const std::string &root = d.responses[i].success.next_topic.id;
        if( !enabled_choice( d, i ) || !starts( root, "BGSS_" ) ||
            root.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_" ) !=
            std::string::npos ) {
            continue;
        }
        std::ifstream file( std::filesystem::u8path( PATH_INFO::user_dir() ) /
                            "npc_actor_cards" / ( root + ".json" ) );
        if( file ) {
            try {
                TextJsonIn input( file );
                TextJsonObject record = input.get_object();
                record.allow_omitted_members();
                for( const std::string topic : record.get_array( "topics" ) ) {
                    if( topic == root && record.has_string( "long" ) ) {
                        const std::string full = record.get_string( "long" );
                        if( !trim( full ).empty() ) {
                            return full;
                        }
                    }
                }
            } catch( const std::exception & ) {
                // A missing or unreadable local card must not prevent conversation.
            }
        }
    }
    return {};
}

mission *offer( const npc &who, int pending )
{
    mission *first = nullptr;
    for( mission *m : who.chatbin.missions ) {
        if( m && ( pending == -1 || m->get_id() == pending ) &&
            m->get_npc_id() == who.getID() && !m->is_assigned() && !m->has_failed() &&
            !m->has_succeeded() && !m->get_radio_meeting() ) {
            if( m == who.chatbin.mission_selected ) {
                return m;
            }
            if( !first ) {
                first = m;
            }
        }
    }
    return first;
}

namespace
{
// Check the actual conditioned response without taking the job or changing which
// mission the native conversation will open if the player switches to options.
std::optional<talk_response> assignment( dialogue &d, mission *m )
{
    mission *previous = d.actor( true )->selected_mission();
    on_out_of_scope restore( [&]() {
        d.actor( true )->select_mission( previous );
    } );
    d.actor( true )->select_mission( m );
    d.gen_responses( talk_topic( "TALK_MISSION_OFFER" ) );
    for( size_t i = 0; i < d.responses.size(); ++i ) {
        const talk_response &r = d.responses[i];
        if( enabled_choice( d, i ) && !r.trial && ( !r.mission_selected || r.mission_selected == m ) &&
            r.success.single_effect == "assign_mission" &&
            r.success.next_topic.id == "TALK_MISSION_ACCEPTED" ) {
            return r;
        }
    }
    return std::nullopt;
}

bool can_present( dialogue &d, const choice &entry, mission *m )
{
    if( !m || ( entry.response.mission_selected && entry.response.mission_selected != m ) ) {
        return false;
    }
    if( entry.response.success.next_topic.id == "TALK_MISSION_LIST" ) {
        d.gen_responses( talk_topic( "TALK_MISSION_LIST" ) );
        bool listed = false;
        for( size_t i = 0; i < d.responses.size(); ++i ) {
            const auto &r = d.responses[i];
            if( r.mission_selected == m && r.success.next_topic.id == "TALK_MISSION_OFFER" &&
                enabled_choice( d, i ) ) {
                listed = true;
                break;
            }
        }
        if( !listed ) {
            return false;
        }
    }
    return assignment( d, m ).has_value();
}
} // namespace

bool accept( dialogue &d, int pending )
{
    npc &who = *d.actor( true )->get_npc();
    mission *m = offer( who, pending );
    if( pending < 0 || !m ) {
        return false;
    }
    const auto response = assignment( d, m );
    if( !response ) {
        return false;
    }
    d.actor( true )->select_mission( m );
    d.apply_response( talk_topic( "TALK_MISSION_OFFER" ), *response, true );
    if( m->get_assigned_player_id() != get_avatar().getID() ) {
        return false;
    }
    remember_event( who, "Player accepted job #" + std::to_string( m->get_id() ) + "." );
    return true;
}

std::vector<choice> choices( dialogue &d, const talk_topic &topic, int pending )
{
    npc &who = *d.actor( true )->get_npc();
    const route mode = select_route( who, topic.id );
    std::vector<choice> result;
    if( mode == route::native ) {
        return result;
    }
    const auto collect = [&]( const std::string & source, const std::string & only ) {
        d.gen_responses( talk_topic( source ) );
        for( size_t i = 0; i < d.responses.size(); ++i ) {
            const talk_response &r = d.responses[i];
            const std::string intent = named_intent( r );
            if( intent.empty() || has( result, intent ) || !enabled_choice( d, i ) ||
                ( !only.empty() && intent != only ) ) {
                continue;
            }
            result.push_back( { intent, r, source } );
        }
    };
    collect( topic.id, {} );
    if( mode == route::social ) {
        collect( "TALK_ALLY_ORDERS", "trade" );
    } else if( mode == route::stranger && !starts( topic.id, "TALK_MISSION_" ) ) {
        // A rolled stranger can enter their conditioned story menu. Keep the
        // actual branch selection, trials and all effects on the native stack.
        d.gen_responses( talk_topic( "TALK_FRIEND_CONVERSATION" ) );
        for( size_t i = 0; i < d.responses.size(); ++i ) {
            if( enabled_choice( d, i ) && starts( d.responses[i].success.next_topic.id, "BGSS_" ) ) {
                // Keep the native safe-space check and its danger response.
                collect( "TALK_ALLY_SOCIAL", "history" );
                break;
            }
        }
    }
    const auto entry = std::find_if( result.begin(), result.end(), []( const choice &c ) {
        return c.intent == "offer";
    } );
    if( entry != result.end() ) {
        const mission *fixed = entry->response.mission_selected;
        mission *m = offer( who, pending < 0 && fixed ? fixed->get_id() : pending );
        if( can_present( d, *entry, m ) ) {
            entry->response.mission_selected = m;
        } else {
            result.erase( entry );
        }
    }
    return result;
}

int offered_job( const std::vector<choice> &allowed )
{
    for( const choice &c : allowed ) {
        if( c.intent == "offer" && c.response.mission_selected ) {
            return c.response.mission_selected->get_id();
        }
    }
    return -1;
}

namespace
{
// CAOL-original motivations for rolled actors. These are acting directions, not
// additional requirements. Only reviewed combinations of native goal and item
// may be described off-device. Never export translated names, scripts or IDs.
struct public_errand {
    const char *type;
    const char *item;
    const char *objective;
    const char *motive;
};

const public_errand *public_objective( const mission &m )
{
    static constexpr public_errand errands[] = {
        { "MISSION_GET_FLAG", "american_flag", "Bring me one American flag.",
          "You want one familiar thing to look up at when nowhere feels like home." },
        { "MISSION_GET_RECORD_WEATHER", "record_weather", "Bring me a weather record.",
          "You miss being able to plan for the weather instead of just enduring it." },
        { "MISSION_GET_RECORD_ACCOUNTING", "record_accounting", "Bring me an accounting record.",
          "You want a paper trail you can check for yourself." },
        { "MISSION_GET_RECORD_PATIENT", "record_patient", "Bring me a patient record.",
          "You care about keeping a trace of a person on paper." },
        { "MISSION_GET_HOLY_SYMBOL", "holy_symbol", "Bring me a holy symbol.",
          "You want something tangible to hold on to when you need faith." }
    };
    const mission_type &type = m.get_type();
    if( type.goal != MGOAL_FIND_ITEM || type.item_id != m.get_item_id() || m.get_item_count() != 1 ||
        type.src.empty() || type.src.back().second.str() != "dda" ) {
        return nullptr;
    }
    for( const public_errand &errand : errands ) {
        if( type.id.str() == errand.type && m.get_item_id().str() == errand.item ) {
            return &errand;
        }
    }
    return nullptr;
}

void describe_job( std::ostream &out, const npc &who, const mission &m, bool local,
                   const char *state )
{
    out << "Your request (" << state << "). ";
    const auto *brief = public_objective( m );
    if( brief ) {
        out << "Request: " << brief->objective << " Why it matters: " << brief->motive;
    } else if( !local ) {
        out << "The exact terms are spoken separately in the game. Introduce the request briefly. "
               "Do not improvise its contents or mention missing data.";
    }
    if( local ) {
        // Only the offer is player-facing here. Advice, start effects, rewards,
        // follow-ups and outcome dialogue may still be gated.
        const auto &type = m.get_type();
        out << "\n" << type.tname();
        const auto it = type.dialogue.find( "offer" );
        if( it != type.dialogue.end() ) {
            out << "\nWhat you can tell them: " << it->second.translated();
        }
    }
    out << "\n";
    if( m.has_succeeded() || m.has_failed() ) {
        return;
    }
    // A target can be generated by the acceptance effect or be an undisclosed
    // script target. Use only a player's already revealed, active map marker.
    if( m.in_progress() && m.has_target() && m.get_dimension() == g->get_dimension_prefix() &&
        overmap_buffer.seen( m.get_target() ) >= om_vision_level::details ) {
        const auto delta = m.get_target() - who.pos_abs_omt();
        out << "The known mission marker is " << ( delta.raw() == tripoint::zero ? "here" :
                direction_name( direction_from( delta.raw() ) ) ) << " from you.\n";
    } else {
        out << "No confirmed location to give. Do not suggest a place or a bearing.\n";
    }
    if( m.in_progress() && m.get_type().goal == MGOAL_FIND_ITEM && m.is_complete( who.getID() ) ) {
        out << "The item check is satisfied. The hand-in is still pending.\n";
    }
}

void quest_context( std::ostream &out, const npc &who, int available, int pending, bool local )
{
    bool current = false;
    if( available >= 0 ) {
        if( const mission *m = offer( who, available ) ) {
            describe_job( out, who, *m, local, available == pending ?
                          "offered, awaiting the player's decision" : "available, not yet offered" );
            current = true;
        }
    }
    std::set<int> included;
    const auto known = [&]( const mission *m ) {
        if( !m || m->get_npc_id() != who.getID() || m->get_assigned_player_id() != get_avatar().getID() ||
            m->get_radio_meeting() || !included.insert( m->get_id() ).second ) {
            return;
        }
        if( m->has_succeeded() || m->has_failed() ) {
            describe_job( out, who, *m, local, m->has_succeeded() ? "resolved, completed" : "resolved, failed" );
        } else if( m->in_progress() ) {
            describe_job( out, who, *m, local, "accepted, still in progress" );
            current = true;
        }
    };
    for( const mission *m : who.chatbin.missions_assigned ) {
        known( m );
    }
    // Native settlement can remove the mission from the speaker's list.
    for( const mission *m : get_avatar().get_completed_missions() ) {
        known( m );
    }
    for( const mission *m : get_avatar().get_failed_missions() ) {
        known( m );
    }
    if( !current ) {
        out << "No current job to offer or report.\n";
    }
}
} // namespace

messages prompt_for( npc &who, const talk_topic &topic, const std::string &opening,
                     const std::vector<choice> &allowed, const std::string &card,
                     const radio_memory::context &memory, const std::string &line, bool local, int pending )
{
    const bool tense = select_route( who, topic.id ) == route::tense;
    // Both paths use a full card. A private card is never a source for the
    // public persona, even if a caller already has it in memory.
    constexpr llm_prompt::conversation kind = llm_prompt::conversation::in_person;
    std::string voice;
    if( llm_prompt::actor_card.enabled( kind ) ) {
        voice = local && !card.empty() ? card : original_card( who.getID() );
    }
    std::ostringstream scene;
    if( tense ) {
        scene << "You are on guard in a tense confrontation.";
    } else if( who.is_player_ally() ) {
        scene << "You belong to the same group.";
    } else {
        scene << "You travel independently of them.";
    }
    scene << "\nCurrent encounter: " << topic.id;
    const bool include_history = llm_prompt::history.enabled( kind );
    if( include_history && local && !opening.empty() ) {
        scene << "\nYour opening words: " << opening;
    }
    std::ostringstream out;
    out << situation( who, voice, scene.str() ) << "\nQuest recollections\n";
    if( tense ) {
        out << "No work to discuss during this confrontation.\n";
    } else {
        quest_context( out, who, offered_job( allowed ), pending, local );
    }
    out << "\nActing\n"
           "Do not act like an assistant; you’re a human barely surviving the apocalypse, "
           "so let your own fears, loyalties and exhaustion decide whether you snap, go quiet, "
           "laugh at the wrong moment or swear you saw a ghost, and never default to being friendly.\n"
           "Speak in your own voice. Don't recite the card or your stats. Use familiar landmarks, "
           "not tile counts. Don't invent quests, items or places. Reply in one or two sentences "
           "without a label, stage directions or a menu. Share private history only when relevant. "
           "Current facts override recollections. A promise is not a completed action.\n"
           "Don't claim to have or lack specific stock. Bandaging supplies indicate possession only. "
           "Never promise treatment on that basis.\n";
    if( !tense ) {
        out << "When asked about work, recall your own need in your own words. Say what you want and "
               "why you care. Answer follow-ups from these facts alone. Never invent terms, locations, "
               "rewards or progress. Questions and promises don't accept or finish a job. "
               "Never offer accepted or resolved work again.\n";
    }
    if( tense ) {
        out << "Maintain your demand. Do not interpret soothing words as consent or surrender. "
               "When unsure, ask what they mean. No offers or recruitment.\n";
    }
    out << "\nActions\nAllowed intents this turn:";
    for( const choice &c : allowed ) {
        out << " " << c.intent;
    }
    out << "\nFor a clear request, speak first and append one vertical bar and the matching intent. ";
    if( has( allowed, "trade" ) ) {
        out << "A request to barter or look through your goods ends with |trade. "
               "A question about a specific item alone doesn't open trade. ";
    }
    if( has( allowed, "history" ) ) {
        out << "Use |history only for an explicit request for your whole life story. "
               "Answer questions about particular memories in ordinary conversation without a suffix. ";
    }
    if( has( allowed, "offer" ) ) {
        out << ( pending < 0 ? "An offer of work ends with |offer. The player still has to accept it. " :
                 "Your offer is still open. Answer questions without repeating the offer or appending |offer. " );
    }
    if( has( allowed, "recruit" ) ) {
        out << "An invitation to join ends with |recruit. The game decides recruitment. ";
    }
    if( !tense ) {
        out << "For a meaningful beat you may instead append |react|anger|exact player quote "
               "for a direct insult, fear for a personal threat, or trust for a specific promise "
               "about an assigned job. Flattery and repeats earn nothing. ";
    }
    out << "Otherwise just talk. Never claim an action has already succeeded.\n";
    messages result;
    bool event_heading = false;
    if( include_history ) {
        for( const radio_memory::turn &turn : memory.recent ) {
            if( turn.meeting_event ) {
                if( !event_heading ) {
                    out << "\nConfirmed events\n";
                    event_heading = true;
                }
                out << "- " << turn.text << "\n";
            } else {
                result.emplace_back( turn.from_player ? "user" : "assistant", turn.text );
            }
        }
    }
    result.insert( result.begin(), { "system", out.str() } );
    result.emplace_back( "user", line );
    return result;
}

// Plain-text companion to the structured request. Never rewrite a role or
// search/replace words inside a player's line, the actor card or a recap.
std::string readable_prompt( const messages &turns, const std::string &player,
                             const std::string &actor )
{
    std::ostringstream out;
    for( const auto &[role, content] : turns ) {
        if( role == "user" || role == "assistant" ) {
            out << ( role == "user" ? player : actor ) << ": ";
        }
        out << content << '\n';
    }
    return out.str();
}

answer interpret( const std::string &line, const std::string &output,
                  const std::vector<choice> &allowed )
{
    answer result;
    std::istringstream input( output );
    std::vector<std::string> parts;
    std::string part;
    while( std::getline( input, part, '|' ) ) {
        parts.push_back( trim( part ) );
    }
    if( parts.empty() || parts.front().empty() || parts.front().front() == '{' ) {
        return result;
    }
    result.speech = parts.front();
    const std::string typed = words( line );
    for( const auto &[intent, examples] : phrases() ) {
        if( has( allowed, intent ) &&
            std::find( examples.begin(), examples.end(), typed ) != examples.end() ) {
            result.intent = intent;
            return result;
        }
    }
    if( parts.size() == 4 && parts[1] == "react" && !parts[3].empty() &&
        ( parts[2] == "anger" || parts[2] == "fear" || parts[2] == "trust" ) &&
        line.find( parts[3] ) != std::string::npos ) {
        result.reaction = parts[2];
        result.evidence = parts[3];
    } else if( parts.size() == 2 && has( allowed, parts[1] ) ) {
        // Only benign navigation can be inferred from free-form requests.
        static const std::set<std::string> navigation = { "trade", "recruit", "offer", "history", "occupation" };
        if( navigation.count( parts[1] ) ) {
            result.intent = parts[1];
        }
    }
    return result;
}

std::string react( npc &who, const std::string &line, const answer &proposal )
{
    if( proposal.evidence.empty() || line.find( proposal.evidence ) == std::string::npos ) {
        return {};
    }
    const std::string evidence = words( proposal.evidence );
    const std::string key = memory_key( who ) + ":reaction:";
    std::string beat;
    int *score = nullptr;
    std::string feedback;
    static const std::regex insult(
        R"(^(you are|youre|you) (an? )?(liar|idiot|coward|fool|jerk|fraud|moron|bastard|piece of trash)$)" );
    static const std::regex threat( R"(^(i will|ill|im going to) (hurt|kill|rob|attack) you$)" );
    if( proposal.reaction == "anger" && words( line ) == evidence &&
        std::regex_match( evidence, insult ) ) {
        beat = "insult";
        score = &who.op_of_u.anger;
        feedback = _( "That hit a nerve." );
    } else if( proposal.reaction == "fear" && words( line ) == evidence &&
               std::regex_match( evidence, threat ) ) {
        beat = "threat";
        score = &who.op_of_u.fear;
        feedback = _( "They look frightened." );
    } else if( proposal.reaction == "trust" && words( line ) == evidence ) {
        for( const mission *m : who.chatbin.missions_assigned ) {
            if( m->get_assigned_player_id() != get_avatar().getID() || !m->in_progress() ||
                m->get_npc_id() != who.getID() || m->get_radio_meeting() ) {
                continue;
            }
            const std::string job = words( m->get_type().tname() );
            if( !job.empty() && ( evidence == "i promise to " + job ||
                                  evidence == "ill " + job || evidence == "i will " + job ) ) {
                beat = "promise:" + std::to_string( m->get_id() );
                score = &who.op_of_u.trust;
                feedback = _( "They seem willing to take you at your word." );
                break;
            }
        }
    }
    if( !score || *score == std::numeric_limits<int>::max() || who.maybe_get_value( key + beat ) ) {
        return {};
    }
    who.set_value( key + beat, "1" );
    ++*score;
    if( who.turned_hostile() ) {
        who.make_angry();
    }
    return feedback;
}

void panel::draw()
{
    ImGui::TextWrapped( "%s", hint.c_str() );
    if( !waiting ) {
        ImGui::PushID( revision );
        if( std::exchange( focus, false ) ) {
            ImGui::SetKeyboardFocusHere();
        }
        if( ImGui::InputTextMultiline( "##say", &draft,
                                       ImVec2( -1, 3 * ImGui::GetTextLineHeightWithSpacing() ),
                                       ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_WordWrap |
                                       ImGuiInputTextFlags_CtrlEnterForNewLine ) ) {
            submitted = true;
        }
        ImGui::PopID();
        if( can_accept ) {
            if( ImGui::Button( _( "Accept quest" ) ) ) {
                accepting = true;
            }
            ImGui::SameLine();
        }
    }
    if( ImGui::Button( _( "Leave" ) ) ) {
        leave = true;
    }
}

std::optional<talk_topic> converse( dialogue &d, dialogue_imgui_impl &window,
                                    const talk_topic &topic, const std::string &opening )
{
    if( !available() ) {
        window.add_to_history( _( "Dialogue unavailable. Using conversation options." ), c_yellow );
        return std::nullopt;
    }
    npc &who = *d.actor( true )->get_npc();
    const bool tense = select_route( who, topic.id ) == route::tense;
    panel ui;
    ui.hint = _( "Type a reply and press Enter. Type “options” for the usual choices." );
    if( tense ) {
        ui.hint = _( "Choose your words carefully. Type “options” to review the risks." );
        for( const choice &c : choices( d, topic ) ) {
            ui.hint += "\n" + phrases().at( c.intent ).front();
            if( c.response.trial ) {
                ui.hint += string_format( "  [%s %d%%]", c.response.trial.name(),
                                          c.response.trial.calc_chance( d ) );
            }
        }
    } else if( topic.id == "TALK_MISSION_INQUIRE" ) {
        ui.hint = _( "Type “report” to discuss the job, or say something else." );
    }
    window.chat = &ui;
    window.hide_ui = false;
    window.scroll_to = cataimgui::scroll::end;
    // The draft editor's Escape-only binding leaves Q and Space available for text.
    input_context input( "RADIO_CHAT", keyboard_mode::keychar );
    input.register_action( "QUIT" );
    input.register_action( "ANY_INPUT" );
    int pending = -1;
    std::shared_ptr<stream> work;
    on_out_of_scope cleanup( [&]() {
        window.chat = nullptr;
        window.hide_ui = false;
        if( work ) {
            work->cancelled = true;
        }
    } );
    const auto draw = [&]() {
        ui_manager::invalidate_all_ui_adaptors();
        ui_manager::redraw();
    };
    semantic_surface_manager *manager = active_semantic_surface_manager();
    std::optional<semantic_surface_scope> scope;
    const auto publish = [&]() {
        if( !manager ) {
            return;
        }
        std::map<std::string, std::string> payload = {
            { "speaker_id", std::to_string( who.getID().get_value() ) },
            { "history", window.history_text() }, { "waiting", ui.waiting ? "true" : "false" },
            { "topic", topic.id }, { "hint", ui.hint },
            { "preview", ui.waiting ? ui.partial : "" }
        };
        std::vector<semantic_action_descriptor> actions = {
            { "npc_chat.leave", "", _( "Leave" ), true },
            { "npc_chat.say", "", _( "Say" ), !ui.waiting }
        };
        if( ui.can_accept && !ui.waiting ) {
            actions.push_back( { "npc_chat.accept", "", _( "Accept quest" ), true } );
        }
        if( scope ) {
            scope->publish( payload, actions );
        } else {
            scope.emplace( *manager, "npc_chat", who.get_name(), payload, actions,
            [&]( const semantic_action_request & r ) -> semantic_action_dispatch_result {
                if( r.stable_id )
            {
                return { false, "unexpected_target" };
            }
            if( r.action_id == "npc_chat.say" && !ui.waiting )
            {
                auto line = r.parameters.find( "text" );
                    if( r.parameters.size() != 1 || line == r.parameters.end() || trim( line->second ).empty() ) {
                        return { false, "invalid_text" };
                    }
                    ui.draft = line->second;
                    ui.submitted = true;
                } else if( r.action_id == "npc_chat.accept" && ui.can_accept && !ui.waiting &&
                           r.parameters.empty() )
                {
                    ui.accepting = true;
                } else if( r.action_id == "npc_chat.leave" && r.parameters.empty() )
                {
                    ui.leave = true;
                } else
                {
                    return { false, "unavailable" };
                }
                return { true, "", "", false, false };
            } );
        }
    };
    const auto read = [&]() {
        draw();
        publish();
        if( scope && scope->consume_request() ) {
            return;
        }
        openclaw_harness_native_input_scope input_phase;
        if( input.handle_input( 25 ) == "QUIT" ) {
            ui.leave = true;
        }
    };
    const auto done = talk_topic( "TALK_DONE" );
    while( !ui.leave ) {
        if( pending >= 0 && !offer( who, pending ) ) {
            pending = -1;
            window.add_to_history( _( "That offer is no longer available." ), c_yellow );
        }
        ui.can_accept = pending >= 0;
        read();
        if( ui.leave ) {
            break;
        }
        if( !ui.submitted && !ui.accepting ) {
            continue;
        }
        const bool from_button = ui.accepting;
        const std::string line = from_button ? _( "Accept quest" ) : trim( ui.draft );
        ui.submitted = ui.accepting = false;
        ui.draft.clear();
        ui.focus = true;
        ++ui.revision;
        if( line.empty() ) {
            continue;
        }
        if( words( line ) == "options" || ( topic.id == "TALK_MISSION_INQUIRE" &&
                                            words( line ) == "report" ) ) {
            return std::nullopt;
        }
        window.scroll_to = cataimgui::scroll::end;
        window.add_to_history( from_button ? line : string_format( _( "\"%s\"" ), line ),
                               _( "You" ), c_light_blue );
        // Punctuation carries intent. A question or a quoted command is speech.
        const std::string command = to_lower_case( line );
        if( from_button || line == _( "Accept quest" ) || command == "accept quest" ) {
            if( ui.can_accept && offered_job( choices( d, topic, pending ) ) == pending &&
                accept( d, pending ) ) {
                window.add_to_history( _( "Quest accepted." ), c_light_green );
            } else {
                window.add_to_history( _( "There is no current offer." ), c_yellow );
            }
            pending = -1;
            continue;
        }
        if( command == "decline quest" ) {
            pending = -1;
            window.add_to_history( _( "Offer dismissed." ) );
            continue;
        }
        work = request( d, topic, opening, line, pending );
        ui.waiting = true;
        ui.partial.clear();
        do {
            {
                std::lock_guard<std::mutex> guard( work->mutex );
                if( work->speech != ui.partial ) {
                    ui.partial = work->speech;
                    window.scroll_to = cataimgui::scroll::end;
                }
            }
            read();
            if( ui.leave ) {
                return done;
            }
        } while( work->current() &&
                 work->result.wait_for( std::chrono::milliseconds( 0 ) ) != std::future_status::ready );
        ui.waiting = false;
        if( work->cancelled || !work->current() ) {
            work->cancelled = true;
            ui.partial.clear();
            window.add_to_history( _( "Dialogue settings changed. Please repeat your last line." ), c_yellow );
            continue;
        }
        const std::string key = work->conversation;
        reply final = work->result.get();
        // Recreate the allowed set at the point of use. No commands are
        // dispatched while streaming or replayed when returning from a modal.
        const auto allowed = choices( d, topic, pending );
        if( work->offer_id != offered_job( allowed ) ) {
            // Even a well-formed answer may belong to a different mission now.
            // Drop its speech, reactions and recap together. Never substitute the next job.
            pending = -1;
            ui.partial.clear();
            window.add_to_history( _( "The available work changed. Ask again." ), c_yellow );
            continue;
        }
        const answer result = interpret( line, final.text, allowed );
        if( result.speech.empty() ) {
            window.add_to_history( _( "No reply from the model. Using conversation options." ), c_yellow );
            return std::nullopt;
        }
        if( final.recap ) {
            radio_memory::apply( std::move( *final.recap ) );
        }
        radio_memory::append( key, true, line );
        radio_memory::append( key, false, result.speech );
        window.add_to_history( string_format( _( "\"%s\"" ), result.speech ),
                               who.get_name(), who.basic_symbol_color() );
        window.scroll_to = cataimgui::scroll::end;
        if( pending >= 0 && declines_work( command ) ) {
            pending = -1;
            window.add_to_history( _( "Offer dismissed." ) );
            continue;
        }
        if( !tense ) {
            const std::string feedback = react( who, line, result );
            if( !feedback.empty() ) {
                window.add_to_history( feedback, c_yellow );
                if( who.is_enemy() ) {
                    return done;
                }
            }
        }
        const auto selected = std::find_if( allowed.begin(), allowed.end(), [&]( const choice & c ) {
            return c.intent == result.intent;
        } );
        if( selected == allowed.end() ) {
            continue;
        }
        if( result.intent == "offer" ) {
            if( pending < 0 && work->offer_id >= 0 ) {
                if( mission *m = offer( who, work->offer_id ) ) {
                    std::string summary = m->get_type().tname();
                    if( !public_objective( *m ) ) {
                        std::string description = m->dialogue_for_topic( "TALK_MISSION_OFFER" );
                        parse_tags( description, get_avatar(), who, d );
                        summary += "\n" + description;
                    }
                    window.add_to_history( summary, c_light_green );
                    pending = m->get_id();
                }
            }
            continue;
        }
        ui.waiting = true;
        ui.partial = result.intent == "trade" ? _( "Opening trade…" ) : _( "Considering…" );
        draw();
        refresh_display();
        publish();
        if( result.intent == "trade" ) {
            // Present the completed line before the inventory covers the conversation.
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds( 900 );
            while( std::chrono::steady_clock::now() < until ) {
                read();
                if( ui.leave ) {
                    return done;
                }
            }
            if( work->cancelled || !work->current() ) {
                ui.waiting = false;
                ui.focus = true;
                continue;
            }
            window.hide_ui = true;
            if( npc_trading::trade( who.get_trade_delegate(), 0, _( "Trade" ) ) ) {
                remember_event( who, "Trade completed." );
                window.add_to_history( _( "Trade completed." ), c_light_green );
            }
            window.hide_ui = false;
            ui.waiting = false;
            ui.focus = true;
            continue;
        }
        const talk_response &r = selected->response;
        const auto consequences = r.get_consequences( d );
        if( tense || consequences.count( dialogue_consequence::hostile ) ||
            consequences.count( dialogue_consequence::helpless ) ) {
            const auto option = selected->response.truetext.translated();
            if( !query_yn( _( "%s  This could put you in danger. Proceed?" ), option ) ) {
                ui.waiting = false;
                ui.focus = true;
                continue;
            }
        }
        if( work->cancelled || !work->current() ) {
            ui.waiting = false;
            ui.focus = true;
            continue;
        }
        return d.apply_response( talk_topic( selected->source ), r, true );
    }
    return done;
}

} // namespace npc_chat
