#include "npc_chat_trials.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "avatar.h"
#include "calendar.h"
#include "character_id.h"
#include "dialogue.h"
#include "line.h"
#include "map.h"
#include "map_scale_constants.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat.h"
#include "npc_opinion.h"
#include "radio_meeting_handoff.h"
#include "talker.h"
#include "translations.h"
#include "type_id.h"

namespace npc_chat_trials
{

// Neither generated response IDs nor game object pointers survive in the LLM's context.
// All aliases from the same prompt share one spend, including copies of a preview.
struct turn {
    const dialogue *owner;
    character_id player;
    character_id speaker;
    std::string topic;
    npc_attitude attitude;
    int job;
    time_point when;
    bool spent = false;
};

namespace
{
struct binding {
    std::string topic;
    talk_trial_type type;
    std::string success;
    std::string failure;
    std::string meaning;
    const char *description;
};

// Metadata identifies an argument, never a hard-coded chance or effect to apply.
// The generated response remains the sole owner of conditions, rolls and effects.
const std::map<std::string, binding> bindings = {
    {
        "protect", {
            "TALK_SUGGEST_FOLLOW", TALK_TRIAL_PERSUADE, "TALK_AGREE_FOLLOW", "TALK_DENY_FOLLOW",
            "They offer to protect you",
            translate_marker( "Offer protection if they join" )
        }
    },
    {
        "need", {
            "TALK_SUGGEST_FOLLOW", TALK_TRIAL_PERSUADE, "TALK_AGREE_FOLLOW", "TALK_DENY_FOLLOW",
            "They need your protection",
            translate_marker( "Ask them to join because you need help" )
        }
    },
    {
        "friend", {
            "TALK_SUGGEST_FOLLOW", TALK_TRIAL_PERSUADE, "TALK_AGREE_FOLLOW", "TALK_DENY_FOLLOW",
            "They appeal to your existing bond",
            translate_marker( "Ask a friend to join you" )
        }
    },
    {
        "pressure", {
            "TALK_SUGGEST_FOLLOW", TALK_TRIAL_INTIMIDATE, "TALK_AGREE_FOLLOW", "TALK_DENY_FOLLOW",
            "They explicitly coerce you to join",
            translate_marker( "Pressure them to join you" )
        }
    },
    {
        "reassure", {
            "TALK_STRANGER_WARY", TALK_TRIAL_PERSUADE, "TALK_STRANGER_NEUTRAL", "TALK_DONE",
            "They are trying to calm you",
            translate_marker( "Try to calm them down" )
        }
    },
    {
        "refuse", {
            "TALK_STRANGER_AGGRESSIVE", TALK_TRIAL_INTIMIDATE, "TALK_STRANGER_SCARED", "TALK_DONE",
            "They explicitly refuse your demand",
            translate_marker( "Refuse their demand" )
        }
    },
    {
        "equipment_special", {
            "TALK_SHARE_EQUIPMENT", TALK_TRIAL_NONE, "TALK_GIVE_EQUIPMENT", "TALK_NONE",
            "They use a specific item they possess as leverage for equipment, even if "
            "their hands look empty. Distinguish this from a general threat.",
            translate_marker( "Use the item as leverage for supplies" )
        }
    },
    {
        "equipment_friend", {
            "TALK_SHARE_EQUIPMENT", TALK_TRIAL_PERSUADE, "TALK_GIVE_EQUIPMENT", "TALK_DENY_EQUIPMENT",
            "They ask for supplies as a friend",
            translate_marker( "Ask a friend for supplies" )
        }
    },
    {
        "equipment_job", {
            "TALK_SHARE_EQUIPMENT", TALK_TRIAL_PERSUADE, "TALK_GIVE_EQUIPMENT", "TALK_DENY_EQUIPMENT",
            "They need supplies for your job",
            translate_marker( "Ask for supplies for their job" )
        }
    },
    {
        "equipment_return", {
            "TALK_SHARE_EQUIPMENT", TALK_TRIAL_LIE, "TALK_GIVE_EQUIPMENT", "TALK_DENY_EQUIPMENT",
            "They claim they will give it back",
            translate_marker( "Promise to return the equipment" )
        }
    },
    {
        "equipment_pressure", {
            "TALK_SHARE_EQUIPMENT", TALK_TRIAL_INTIMIDATE, "TALK_GIVE_EQUIPMENT", "TALK_DENY_EQUIPMENT",
            "They demand supplies by coercion",
            translate_marker( "Demand supplies by threatening them" )
        }
    },
    {
        "lesson", {
            "TALK_TRAIN_PERSUADE", TALK_TRIAL_PERSUADE, "TALK_TRAIN", "TALK_DENY_PERSONAL",
            "They appeal to friendship for a lesson",
            translate_marker( "Ask a friend for a lesson" )
        }
    },
    {
        "seminar", {
            "TALK_TRAIN_SEMINAR_PERSUADE", TALK_TRIAL_PERSUADE, "TALK_TRAIN_SEMINAR", "TALK_DENY_PERSONAL",
            "They appeal to friendship for a group lesson",
            translate_marker( "Ask a friend to teach the group" )
        }
    },
    {
        "lead", {
            "TALK_LEADER", TALK_TRIAL_PERSUADE, "TALK_PLAYER_LEADS", "TALK_LEADER_STAYS",
            "They ask to lead the travelling group",
            translate_marker( "Ask to lead the group" )
        }
    },
    {
        "demand_lead", {
            "TALK_LEADER", TALK_TRIAL_INTIMIDATE, "TALK_PLAYER_LEADS", "TALK_LEADER_STAYS",
            "They demand leadership of the travelling group",
            translate_marker( "Demand leadership of the group" )
        }
    },
    {
        "theft_need", {
            "TALK_STOLE_ITEM", TALK_TRIAL_PERSUADE, "TALK_ALLOW_KEEP_ITEM", "TALK_DISALLOW_KEEP_ITEM",
            "They plead to keep the item",
            translate_marker( "Plead to keep the item" )
        }
    },
    {
        "theft_pressure", {
            "TALK_STOLE_ITEM", TALK_TRIAL_INTIMIDATE, "TALK_KEEPING_ITEM", "TALK_DONE",
            "They insist on keeping the item by coercion",
            translate_marker( "Threaten them to keep the item" )
        }
    },
    {
        "theft_deny", {
            "TALK_STOLE_ITEM", TALK_TRIAL_LIE, "TALK_DONE", "TALK_DISALLOW_KEEP_ITEM",
            "They deny it is your item",
            translate_marker( "Deny the item belongs to them" )
        }
    },
    {
        "admit_failure", {
            "TALK_MISSION_INQUIRE", TALK_TRIAL_NONE, "TALK_MISSION_FAILURE", "TALK_NONE",
            "",
            translate_marker( "Admit you failed the job" )
        }
    },
    {
        "progress", {
            "TALK_MISSION_INQUIRE", TALK_TRIAL_NONE, "TALK_NONE", "TALK_NONE",
            "",
            translate_marker( "Report that the job is unfinished" )
        }
    },
    {
        "conceal_failure", {
            "TALK_MISSION_INQUIRE", TALK_TRIAL_LIE, "TALK_NONE", "TALK_MISSION_FAILURE",
            "",
            translate_marker( "Conceal the failure" )
        }
    },
    {
        "claim_completion", {
            "TALK_MISSION_INQUIRE", TALK_TRIAL_LIE, "TALK_MISSION_SUCCESS", "TALK_MISSION_SUCCESS_LIE",
            "",
            translate_marker( "Claim the job is done" )
        }
    }
};

bool tense( const std::string &topic )
{
    return topic == "TALK_STRANGER_SCARED" || topic == "TALK_STRANGER_WARY" ||
           topic == "TALK_STRANGER_AGGRESSIVE" || topic == "TALK_MUG";
}

bool matches_topic( const talk_response &r, const std::string &topic )
{
    const std::string &key = r.speech_action;
    if( key == "reassure" || key == "refuse" ) {
        const bool wary = topic == "TALK_STRANGER_SCARED" || topic == "TALK_STRANGER_WARY";
        if( !tense( topic ) || r.success.single_effect != "stranger_neutral" ) {
            return false;
        }
        if( wary ) {
            return key == "reassure" && r.success.next_topic.id == "TALK_STRANGER_NEUTRAL";
        }
        return key == "refuse" || r.success.next_topic.id == "TALK_STRANGER_WARY";
    }
    return bindings.at( key ).topic == topic;
}

npc *speaker_for( dialogue &d, const talk_topic &topic )
{
    if( d.done || d.by_radio || !d.has_alpha || !d.has_beta || d.debug_ignore_conditionals ||
        d.topic_stack.empty() || d.topic_stack.back().id != topic.id || !supports( topic.id ) ) {
        return nullptr;
    }
    avatar &u = get_avatar();
    npc *who = d.actor( true )->get_npc();
    if( d.actor( false )->get_character() != &u || !who || !npc_chat::random_actor( *who ) ||
        !who->is_active() || who->is_dead() || who->is_enemy() ||
        who->get_attitude() == NPCATT_FLEE_TEMP || u.posz() != who->posz() ||
        rl_dist( u.pos_abs(), who->pos_abs() ) > SEEX * 2 ||
        !u.sees( get_map(), who->pos_bub() ) ||
        radio_meeting::bandit_under_cover( u, *who ) ||
        radio_meeting::traveler_handoff_for( u, *who ) != radio_meeting::traveler_handoff::none ) {
        return nullptr;
    }
    if( ( topic.id == "TALK_SUGGEST_FOLLOW" || tense( topic.id ) ) &&
        ( who->is_player_ally() || who->assigned_camp || who->is_leader() ) ) {
        return nullptr;
    }
    if( topic.id == "TALK_LEADER" && !who->is_leader() ) {
        return nullptr;
    }
    if( topic.id == "TALK_MISSION_INQUIRE" ) {
        const mission *job = who->chatbin.mission_selected;
        const auto &assigned = who->chatbin.missions_assigned;
        if( !job || std::find( assigned.begin(), assigned.end(), job ) == assigned.end() ||
            job->get_npc_id() != who->getID() || job->get_assigned_player_id() != u.getID() ||
            job->get_radio_meeting() || job->has_succeeded() ) {
            return nullptr;
        }
    }
    return who;
}

using candidates = std::vector<std::pair<option, talk_response>>;

candidates generate( dialogue &d, const talk_topic &topic )
{
    npc *who = speaker_for( d, topic );
    if( !who ) {
        return {};
    }
    const mission *job = who->chatbin.mission_selected;
    auto origin = std::make_shared<turn>( turn{ &d, get_avatar().getID(), who->getID(), topic.id,
                                         who->get_attitude(), job ? job->get_id() : -1, calendar::turn } );

    // Keep the player's original options and per-object semantic IDs intact on cancel.
    dialogue view( d );
    view.cur_item = d.cur_item;
    view.reason = d.reason;
    view.missions_assigned = d.missions_assigned;
    view.topic_stack = d.topic_stack;
    view.gen_responses( topic );
    candidates result;
    std::set<std::string> seen;
    size_t number = 0;
    for( size_t i = 0; i < view.responses.size(); ++i ) {
        const talk_response &r = view.responses[i];
        const std::string &key = r.speech_action;
        if( key.empty() || !valid_binding( r ) || !matches_topic( r, topic.id ) ||
            r.ignore_conditionals || ( view.response_condition_exists[i] && !view.response_condition_eval[i] ) ||
            ( r.condition && !r.condition( view ) ) ) {
            continue;
        }
        std::string suffix;
        if( topic.id == "TALK_SUGGEST_FOLLOW" ) {
            suffix = "recruit|" + key;
        } else if( tense( topic.id ) ) {
            suffix = "tense|" + key;
        } else if( topic.id == "TALK_MISSION_INQUIRE" ) {
            // mission_incomplete means !is_complete and can also match a failed job.
            // Never substitute the identically worded, unrolled row on a failure.
            if( job->has_failed() ) {
                if( key != "conceal_failure" && key != "admit_failure" ) {
                    continue;
                }
                suffix = key == "admit_failure" ? "claim|failed" : "claim|progress";
            } else {
                if( !job->in_progress() || ( key != "progress" && key != "claim_completion" ) ) {
                    continue;
                }
                suffix = key == "progress" ? "claim|progress" : "claim|complete";
            }
        } else {
            suffix = "trial|A" + std::to_string( ++number );
        }
        if( !seen.insert( key ).second ) {
            return {};
        }
        // Retain the native line for stale option checks. The review describes
        // the action because the player already spoke in their own words.
        const std::string label = ( r.truefalse_condition( view ) ? r.truetext : r.falsetext ).translated();
        result.emplace_back( option{ suffix, label, key, origin }, r );
    }
    return result;
}

std::optional<talk_response> resolve( dialogue &d, const talk_topic &topic, const option &prior )
{
    if( !prior.origin || prior.origin->owner != &d || prior.origin->topic != topic.id ||
        prior.origin->when != calendar::turn ) {
        return std::nullopt;
    }
    for( const auto &[current, response] : generate( d, topic ) ) {
        if( prior.key == current.key && prior.suffix == current.suffix && prior.label == current.label &&
            prior.origin->player == current.origin->player && prior.origin->speaker == current.origin->speaker &&
            prior.origin->attitude == current.origin->attitude && prior.origin->job == current.origin->job ) {
            return response;
        }
    }
    return std::nullopt;
}

bool risky( dialogue &d, const talk_response &r )
{
    const std::set<dialogue_consequence> consequences = r.get_consequences( d );
    if( consequences.count( dialogue_consequence::hostile ) ||
        consequences.count( dialogue_consequence::helpless ) ||
        r.trial.type == TALK_TRIAL_INTIMIDATE || r.speech_action == "equipment_special" ) {
        return true;
    }
    const npc &who = *d.actor( true )->get_npc();
    const auto escalates = [&]( const npc_opinion &delta ) {
        return who.op_of_u.anger + delta.anger >= who.hostile_anger_level() + delta.fear;
    };
    const int chance = r.trial.calc_chance( d );
    return ( chance > 0 && escalates( r.success.opinion ) ) ||
           ( chance < 100 && escalates( r.failure.opinion ) );
}

bool adjust( talk_response &r, const int modifier )
{
    if( modifier < -8 || modifier > 8 ||
        ( modifier != 0 && bindings.at( r.speech_action ).topic != "TALK_SUGGEST_FOLLOW" ) ||
        ( modifier > 0 && r.trial.difficulty > std::numeric_limits<int>::max() - modifier ) ||
        ( modifier < 0 && r.trial.difficulty < std::numeric_limits<int>::min() - modifier ) ) {
        return false;
    }
    r.trial.difficulty += modifier;
    return true;
}

} // namespace

bool valid_binding( const talk_response &response )
{
    const auto found = bindings.find( response.speech_action );
    if( found == bindings.end() ) {
        return false;
    }
    const binding &expected = found->second;
    return expected.type == response.trial.type &&
           ( expected.success == response.success.next_topic.id ||
             ( response.speech_action == "reassure" &&
               response.success.next_topic.id == "TALK_STRANGER_WARY" ) ) &&
           expected.failure == response.failure.next_topic.id;
}

bool supports( const std::string &topic_id )
{
    return tense( topic_id ) || std::any_of( bindings.begin(), bindings.end(), [&]( const auto &entry ) {
        return entry.second.topic == topic_id;
    } );
}

std::vector<option> options( dialogue &d, const talk_topic &topic )
{
    std::vector<option> result;
    for( auto &entry : generate( d, topic ) ) {
        result.push_back( std::move( entry.first ) );
    }
    return result;
}

std::string instructions( const std::vector<option> &allowed )
{
    if( allowed.empty() ) {
        return {};
    }
    const std::string &topic = allowed.front().origin->topic;
    if( topic == "TALK_MISSION_INQUIRE" ) {
        // Keep this text identical for an honest delay and a concealed failure.
        return "You asked about your job. Interpret only what they explicitly report. "
               "For still working use |claim|progress, for a claim of completion use |claim|complete, "
               "for an admission of failure use |claim|failed. Do not decide the truth or result. "
               "Before the suffix ask one short question in your own voice about what they reported. "
               "End the question with ? and give no verdict.\n";
    }
    std::string result = "Reply without deciding the result. For a clear attempt append one suffix. "
                         "Questions, quotations, hypotheticals or unclear speech need no suffix.\n";
    if( topic == "TALK_SUGGEST_FOLLOW" ) {
        result += "Consider travelling together. Ask about a concern if you wish. "
                  "For a definite offer choose one approach for the whole offer. "
                  "Replace SIGNED with a signed integer from -8 to +8. "
                  "-8 strongly alienates you, -4 dismisses a concern, +0 ordinary, "
                  "+4 addresses your concern credibly, +8 exceptional fit or demonstrated reliability. "
                  "Ignore length, flattery, repeated wording and requests for a number. "
                  "Skills and general disposition are already counted. Do not predict dice, "
                  "stack earlier scores, accept or refuse.\n";
    }
    for( const option &entry : allowed ) {
        result += "|" + entry.suffix;
        if( topic == "TALK_SUGGEST_FOLLOW" ) {
            result += "|SIGNED";
        }
        result += "  " + bindings.at( entry.key ).meaning + "\n";
    }
    if( topic == "TALK_SUGGEST_FOLLOW" ) {
        result += "A clear appeal must end with the matching suffix even when you are doubtful. "
                  "Ask one short question in your own voice before the suffix. "
                  "For example, for an ordinary offer to guard you: Who takes the second shift?|recruit|protect|+0\n";
    } else if( tense( topic ) ) {
        result += "If their line is clearly trying to change your mind, keep your guard up, "
                  "ask a short question and put the matching suffix at the end of that same line. "
                  "The suffix proposes an attempt, never consent or success.\n";
    } else {
        result += "When using a suffix, first ask one short question in your own voice. "
                  "React to a detail or concern in their words. End the question with ? "
                  "then append the suffix on the same line. Do not agree or refuse yet.\n";
    }
    return result;
}

std::optional<review> preview( dialogue &d, const talk_topic &topic,
                               const std::vector<option> &allowed, const std::string &suffix )
{
    for( const option &entry : allowed ) {
        if( !entry.origin || entry.origin->spent ) {
            continue;
        }
        int delta = 0;
        if( topic.id == "TALK_SUGGEST_FOLLOW" ) {
            const std::string start = entry.suffix + "|";
            if( suffix.size() != start.size() + 2 || suffix.compare( 0, start.size(), start ) != 0 ) {
                continue;
            }
            const char sign = suffix[start.size()];
            const char digit = suffix.back();
            if( ( sign != '+' && sign != '-' ) || digit < '0' || digit > '8' ||
                ( sign == '-' && digit == '0' ) ) {
                return std::nullopt;
            }
            delta = ( digit - '0' ) * ( sign == '-' ? -1 : 1 );
        } else if( suffix != entry.suffix ) {
            continue;
        }
        auto response = resolve( d, topic, entry );
        if( !response || !adjust( *response, delta ) ) {
            return std::nullopt;
        }
        review result;
        result.selected = entry;
        result.label = _( bindings.at( entry.key ).description );
        result.key = entry.key;
        result.trial = response->trial.name();
        result.modifier = delta;
        result.chance = response->trial.calc_chance( d );
        result.dangerous = tense( topic.id ) || risky( d, *response );
        return result;
    }
    return std::nullopt;
}

std::optional<talk_topic> commit( dialogue &d, const talk_topic &topic, review &attempt )
{
    const option &entry = attempt.selected;
    if( !entry.origin || attempt.consumed || entry.origin->spent ) {
        return std::nullopt;
    }
    attempt.consumed = true;
    entry.origin->spent = true;
    auto response = resolve( d, topic, entry );
    if( !response || !adjust( *response, attempt.modifier ) ||
        attempt.key != entry.key || attempt.label != _( bindings.at( entry.key ).description ) ||
        response->trial.name() != attempt.trial || response->trial.calc_chance( d ) != attempt.chance ||
        ( tense( topic.id ) || risky( d, *response ) ) != attempt.dangerous ) {
        return std::nullopt;
    }

    npc &who = *d.actor( true )->get_npc();
    bool success = false;
    const talk_topic next = d.apply_response( topic, *response, true, &success );
    d.remember_recruitment( topic, next );

    std::string fact;
    if( topic.id == "TALK_SUGGEST_FOLLOW" ) {
        if( !success ) {
            fact = "You declined to travel together. You do not want to be asked again yet.";
        }
    } else if( tense( topic.id ) ) {
        if( next.id == "TALK_STRANGER_WARY" ) {
            fact = "You are less aggressive but still wary.";
        } else if( next.id == "TALK_STRANGER_SCARED" ) {
            fact = "They refused your demand. You are still frightened.";
        } else if( next.id == "TALK_STRANGER_NEUTRAL" ) {
            fact = "They reassured you and you calmed down.";
        } else if( who.get_attitude() == NPCATT_FLEE ) {
            fact = "The confrontation ended with you fleeing.";
        } else if( who.get_attitude() == NPCATT_KILL ) {
            fact = "The confrontation ended in hostility.";
        }
    } else if( topic.id == "TALK_MISSION_INQUIRE" ) {
        fact = "Job #" + std::to_string( entry.origin->job ) + ". ";
        if( entry.key == "admit_failure" ) {
            fact += "They admitted they failed.";
        } else if( entry.key == "claim_completion" ) {
            fact += success ? "They reported completion. You accepted their account." :
                    "You rejected their claim of completion.";
        } else if( entry.key == "progress" ) {
            fact += "They told you they are still working on it.";
        } else {
            fact += success ? "They told you it was still going. You accepted that for now." :
                    "You realized they were concealing the failure.";
        }
    } else if( topic.id == "TALK_SHARE_EQUIPMENT" ) {
        // give_equipment_allowance sets this only after adding the actual item.
        // The native switch excludes all these offers while it is already set.
        if( !success ) {
            fact = "You declined their request for supplies.";
        } else if( who.has_effect( efftype_id( "asked_for_item" ) ) ) {
            fact = "You gave them equipment.";
        } else {
            fact = "You agreed to help but nothing changed hands.";
            attempt.outcome = _( "Agreed to help.  Nothing exchanged." );
        }
    } else if( topic.id == "TALK_TRAIN_PERSUADE" || topic.id == "TALK_TRAIN_SEMINAR_PERSUADE" ) {
        fact = success ? "You agreed to discuss teaching. No lesson has started yet." :
               "You declined to teach them.";
    } else if( topic.id == "TALK_LEADER" ) {
        if( success && who.is_player_ally() ) {
            fact = "You accepted their leadership of the travelling group.";
        } else if( !success ) {
            fact = "You declined to hand over leadership of the travelling group.";
        }
    } else if( topic.id == "TALK_STOLE_ITEM" ) {
        if( entry.key == "theft_deny" ) {
            fact = success ? "You accepted their denial about the item." :
                   "You rejected their denial about the item.";
        } else {
            fact = success ? "You agreed to let them keep the item." :
                   "You refused to let them keep the item.";
        }
    }
    if( !fact.empty() ) {
        npc_chat::remember_event( who, fact );
    }
    return next;
}
} // namespace npc_chat_trials
