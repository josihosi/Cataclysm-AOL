#include "npc_promises.h"

#include <algorithm>
#include <limits>
#include <regex>
#include <sstream>
#include <utility>

#include "avatar.h"
#include "calendar.h"
#include "game.h"
#include "item.h"
#include "json.h"
#include "line.h"
#include "mission.h"
#include "npc.h"
#include "npc_chat.h"
#include "output.h"
#include "string_formatter.h"
#include "translations.h"
#include "uilist.h"

namespace npc_promises
{
namespace
{
struct record {
    int id = 0;
    std::string name;
    offer terms;
    int delivered = 0;
    bool missed = false;
    bool applied = false;
    bool released = false;
    time_point agreed;
    time_point settled;

    int required() const {
        const auto &t = terms.goods;
        return t.water_ml > 0 ? t.water_ml : t.food_kcal > 0 ? t.food_kcal : t.amount;
    }

    bool full() const {
        return delivered >= required();
    }

    bool belongs( const npc &who ) const {
        return terms.player == get_avatar().getID() && terms.recipient == who.getID();
    }

    bool valid() const {
        return !released && terms.goods.item.is_valid() && required() > 0 &&
               delivered >= 0 && delivered <= required();
    }

    std::string status() const {
        if( !valid() ) {
            return _( "Closed" );
        }
        if( full() ) {
            return missed ? _( "Delivered late" ) : _( "Kept" );
        }
        return string_format( missed ? _( "Overdue (%1$d/%2$d)" ) : _( "Open (%1$d/%2$d)" ),
                              delivered, required() );
    }

    void serialize( JsonOut &jo ) const {
        jo.start_object();
        jo.member( "id", id );
        jo.member( "version", 1 );
        jo.member( "recipient_name", name );
        jo.member( "replaces", terms.replaces );
        jo.member( "player", terms.player.get_value() );
        jo.member( "recipient", terms.recipient.get_value() );
        jo.member( "goods", terms.goods );
        jo.member( "due", terms.due );
        jo.member( "conditional", terms.conditional );
        jo.member( "delivered", delivered );
        jo.member( "missed", missed );
        jo.member( "applied", applied );
        jo.member( "released", released );
        jo.member( "agreed", agreed );
        jo.member( "settled", settled );
        jo.end_object();
    }

    void deserialize( const JsonObject &jo ) {
        jo.read( "id", id );
        const int version = jo.get_int( "version", 1 );
        jo.read( "recipient_name", name );
        jo.read( "replaces", terms.replaces );
        terms.player = character_id( jo.get_int( "player" ) );
        terms.recipient = character_id( jo.get_int( "recipient" ) );
        jo.read( "goods", terms.goods );
        jo.read( "due", terms.due );
        jo.read( "conditional", terms.conditional );
        jo.read( "delivered", delivered );
        jo.read( "missed", missed );
        jo.read( "applied", applied );
        jo.read( "released", released );
        released = released || version != 1;
        jo.read( "agreed", agreed );
        jo.read( "settled", settled );
    }
};

std::vector<record> records;
std::optional<time_point> first_due;

void schedule( const record &r )
{
    if( !r.full() && !r.missed && r.valid() && ( !first_due || r.terms.due < *first_due ) ) {
        first_due = r.terms.due;
    }
}

std::string goods_text( const radio_meeting::term &t )
{
    if( t.water_ml > 0 ) {
        return string_format( _( "%d ml drinking water" ), t.water_ml );
    }
    if( t.food_kcal > 0 ) {
        return string_format( _( "%d kcal of edible food" ), t.food_kcal );
    }
    if( !t.item.is_valid() ) {
        return _( "Unavailable item" );
    }
    return string_format( _( "%1$d × %2$s" ), t.amount, item::nname( t.item, t.amount ) );
}

bool overlaps( const radio_meeting::term &a, const radio_meeting::term &b )
{
    return a.item == b.item || ( a.water_ml > 0 && b.water_ml > 0 ) ||
           ( a.food_kcal > 0 && b.food_kcal > 0 );
}

bool already_owed( const npc &who, const radio_meeting::term &goods, int ignore = 0 )
{
    for( const record &r : records ) {
        if( r.id != ignore && r.belongs( who ) && !r.full() && !r.released &&
            overlaps( goods, r.terms.goods ) ) {
            return true;
        }
    }
    for( const mission *m : who.chatbin.missions_assigned ) {
        if( !m || !m->in_progress() || m->get_assigned_player_id() != get_avatar().getID() ) {
            continue;
        }
        if( m->get_radio_meeting() ) {
            for( const auto &term : m->get_radio_meeting()->goods ) {
                if( overlaps( goods, term ) ) {
                    return true;
                }
            }
        } else if( m->get_item_id() == goods.item ) {
            return true;
        }
    }
    return false;
}

void apply( record &r, npc &who )
{
    if( !r.belongs( who ) || !r.valid() || r.applied || ( !r.missed && !r.full() ) ) {
        return;
    }
    if( who.is_dead() ) {
        r.released = true;
        return;
    }
    r.applied = true;
    r.settled = r.missed ? r.terms.due : calendar::turn;
    // A trivial loop of returning and giving the same item cannot farm trust.
    const bool repeated = std::any_of( records.begin(), records.end(), [&]( const record &other ) {
        return other.id != r.id && other.belongs( who ) && other.full() && !other.missed &&
               other.applied && overlaps( other.terms.goods, r.terms.goods );
    } );
    int &trust = who.op_of_u.trust;
    if( r.missed && trust > std::numeric_limits<int>::min() ) {
        --trust;
    } else if( !r.missed && !repeated && trust < std::numeric_limits<int>::max() ) {
        ++trust;
    }
    npc_chat::remember_event( who, r.missed ?
                              ( r.delivered > 0 ? "You received only part of the promised goods by the deadline." :
                                "They missed the agreed delivery deadline." ) :
                              "You received their promised goods on time." );
}

void credit( record &r, npc &who, int amount )
{
    if( amount <= 0 || !r.valid() || r.full() ) {
        return;
    }
    r.delivered += std::min( amount, r.required() - r.delivered );
    if( r.missed && r.full() ) {
        npc_chat::remember_event( who, "They delivered the promised goods, but late." );
    } else if( !r.full() ) {
        npc_chat::remember_event( who, "You received part of the promised goods." );
    }
    apply( r, who );
}
} // namespace

std::string offer::description() const
{
    return string_format( _( "%1$s by %2$s" ), goods_text( goods ), to_string( due ) );
}

std::string offer::review() const
{
    if( replaces ) {
        for( const record &r : records ) {
            if( r.id == replaces ) {
                return string_format( _( "Change %1$s to %2$s by %3$s (%4$d already delivered)" ),
                                      r.terms.description(), goods_text( goods ), to_string( due ), r.delivered );
            }
        }
    }
    return description();
}

std::optional<offer> parse( const npc &who, const std::string &line )
{
    if( line.empty() || line.size() > 300 || line.find_first_of( "|?\"\r\n" ) != std::string::npos ) {
        return std::nullopt;
    }
    // Only explicit first-person commitments. The model never chooses an item or a clock
    // independently of the player's words. Review displays the actual resolved unit.
    static const std::regex syntax(
        R"(^(?:(?:if you (?:join me|come with me)|come with me|join me)[, ]+(?:and )?)?(?:i(?:'ll| will| promise to|’ll)) (?:bring|get|give|find) (?:you )?(a|an|one|two|three|four|five|[1-9][0-9]{0,3}) ([^,!?;]{1,90}) (?:by|before) (sunset tomorrow|tomorrow at sunset|tomorrow evening|tomorrow night|sunset|sunset today|tonight|tomorrow morning|sunrise tomorrow|noon tomorrow)(?: if you (?:come with me|join me))?[.!]?$)",
        std::regex::icase );
    std::smatch m;
    const std::string normalized = to_lower_case( line );
    const bool revision = normalized.rfind( "instead, ", 0 ) == 0;
    const std::string proposal = revision ? line.substr( 9 ) : line;
    if( !std::regex_match( proposal, m, syntax ) ) {
        return std::nullopt;
    }
    std::string amount = to_lower_case( m[1].str() );
    if( amount == "a" || amount == "an" || amount == "one" ) {
        amount = "1";
    } else if( amount == "two" || amount == "three" || amount == "four" || amount == "five" ) {
        amount = amount == "two" ? "2" : amount == "three" ? "3" : amount == "four" ? "4" : "5";
    }
    const std::string subject = to_lower_case( m[2].str() );
    const auto goods = radio_meeting::parse_goods( ";" + amount + " " + subject );
    if( !goods || goods->size() != 1 ) {
        return std::nullopt;
    }
    int replaces = 0;
    if( revision ) {
        for( const record &r : records ) {
            if( r.belongs( who ) && r.valid() && !r.missed && !r.full() &&
                r.terms.goods.item == goods->front().item && overlaps( r.terms.goods, goods->front() ) ) {
                replaces = r.id;
            }
        }
    }
    if( ( revision && !replaces ) || already_owed( who, goods->front(), replaces ) ) {
        return std::nullopt;
    }
    const std::string when = to_lower_case( m[3].str() );
    const time_point day = when.find( "tomorrow" ) != std::string::npos ?
                           calendar::turn + 1_days : calendar::turn;
    const time_point due = when == "tomorrow morning" || when == "sunrise tomorrow" ?
                           sunrise( day ) : when == "noon tomorrow" ? noon( day ) : sunset( day );
    if( due <= calendar::turn ) {
        return std::nullopt;
    }
    const bool conditional = normalized.find( "join me" ) != std::string::npos ||
                             normalized.find( "come with me" ) != std::string::npos;
    if( revision && conditional ) {
        return std::nullopt;
    }
    return offer{ get_avatar().getID(), who.getID(), goods->front(), due, conditional, replaces };
}

bool agree( npc &who, const offer &terms )
{
    reconcile( who );
    if( terms.player != get_avatar().getID() || terms.recipient != who.getID() ||
        !terms.recipient.is_valid() || !terms.player.is_valid() || who.is_dead() || who.is_enemy() ||
        ( terms.conditional && !who.is_player_ally() ) || terms.due <= calendar::turn ||
        already_owed( who, terms.goods, terms.replaces ) ) {
        return false;
    }
    record r;
    r.terms = terms;
    r.name = who.get_name();
    if( !r.valid() || r.full() ) {
        return false;
    }
    if( terms.replaces ) {
        auto prior = std::find_if( records.begin(), records.end(), [&]( const record &e ) {
            return e.id == terms.replaces && e.belongs( who ) && e.valid() && !e.missed && !e.full() &&
                   e.terms.goods.item == terms.goods.item && e.delivered < r.required() &&
                   ( e.terms.goods.food_kcal > 0 ) == ( terms.goods.food_kcal > 0 ) &&
                   ( e.terms.goods.water_ml > 0 ) == ( terms.goods.water_ml > 0 );
        } );
        if( prior == records.end() ) {
            return false;
        }
        r.delivered = prior->delivered;
        prior->released = true;
    }
    r.agreed = calendar::turn;
    r.id = static_cast<int>( records.size() ) + 1;
    records.push_back( r );
    schedule( r );
    npc_chat::remember_event( who, terms.replaces ? "You agreed to revised delivery terms." :
                              "They agreed to deliver goods to you by a deadline." );
    return true;
}

void release( const npc &who )
{
    for( record &r : records ) {
        if( !r.full() && r.terms.recipient == who.getID() ) {
            r.released = true;
        }
    }
}

std::optional<int> release_request( const npc &who, const std::string &line )
{
    static const std::regex request(
        R"(^(?:please |(?:can|could|will|would) you )?(?:let me (?:off the hook|out of (?:my|our|the) (?:promise|deal|agreement))|release me from (?:my|our|the) promise|forgive (?:my|the) debt)[.?!]?$)",
        std::regex::icase );
    if( line.empty() || line.size() > 100 || !std::regex_match( line, request ) ) {
        return std::nullopt;
    }
    std::optional<int> id;
    for( const record &r : records ) {
        if( r.belongs( who ) && r.valid() && !r.full() && !r.missed && calendar::turn <= r.terms.due ) {
            if( id ) {
                return std::nullopt;
            }
            id = r.id;
        }
    }
    return id;
}

bool forgive( npc &who, int id )
{
    for( record &r : records ) {
        if( r.id == id && r.belongs( who ) && r.valid() && !r.full() && !r.missed &&
            calendar::turn <= r.terms.due && !who.is_dead() && !who.is_enemy() ) {
            r.released = true;
            r.settled = calendar::turn;
            npc_chat::remember_event( who, "You released them from the delivery agreement. No goods changed hands." );
            return true;
        }
    }
    return false;
}

std::string journal()
{
    std::string text;
    for( const record &r : records ) {
        if( r.valid() && !r.full() && r.terms.player == get_avatar().getID() ) {
            text += r.name + " — " + r.status() + " — " + r.terms.description() + "\n";
        }
    }
    return text;
}

void process()
{
    if( !first_due || calendar::turn <= *first_due ) {
        return;
    }
    first_due.reset();
    for( record &r : records ) {
        if( r.released || r.full() || r.missed ) {
            continue;
        }
        if( !r.valid() ) {
            r.released = true;
        } else if( calendar::turn > r.terms.due ) {
            r.missed = true;
            if( g && r.terms.player == get_avatar().getID() ) {
                if( npc *who = g->find_npc( r.terms.recipient ) ) {
                    apply( r, *who );
                }
            }
        } else {
            schedule( r );
        }
    }
}

void reconcile( npc &who )
{
    process();
    for( record &r : records ) {
        apply( r, who );
    }
}

bool has_records( const npc &who )
{
    return std::any_of( records.begin(), records.end(), [&]( const record &r ) {
        return r.belongs( who ) && r.valid();
    } );
}

std::string deliver( npc &who, int id )
{
    reconcile( who );
    if( who.is_enemy() || who.is_dead() || rl_dist( who.pos_bub(), get_avatar().pos_bub() ) > 1 ) {
        return _( "You need to be next to them to hand it over." );
    }
    for( record &r : records ) {
        if( r.id != id || !r.belongs( who ) || r.full() || !r.valid() ) {
            continue;
        }
        auto remaining = r.terms.goods;
        int &quantity = remaining.water_ml > 0 ? remaining.water_ml :
                        remaining.food_kcal > 0 ? remaining.food_kcal : remaining.amount;
        quantity -= r.delivered;
        const int moved = handover( who, remaining );
        if( moved <= 0 ) {
            return _( "No matching goods could be handed over." );
        }
        credit( r, who, moved );
        get_avatar().mod_moves( -to_moves<int>( 1_seconds ) );
        return r.status() + " — " + r.terms.description();
    }
    return _( "There is no outstanding delivery." );
}

void given_for_use( npc &who, const item &goods, int count )
{
    if( count < 1 ) {
        return;
    }
    reconcile( who );
    for( record &r : records ) {
        if( r.belongs( who ) && r.valid() && !r.full() ) {
            const int per = unit_credit( who, goods, r.terms.goods );
            if( per > 0 ) {
                credit( r, who, std::min<int64_t>( r.required() - r.delivered,
                                                  static_cast<int64_t>( count ) * per ) );
                return;
            }
        }
    }
}

std::string summary( const npc &who )
{
    std::string result;
    for( const record &r : records ) {
        if( r.belongs( who ) && r.valid() ) {
            if( !result.empty() ) {
                result += "\n";
            }
            result += r.status() + " — " + r.terms.description();
        }
    }
    return result;
}

std::string manage( npc &who )
{
    reconcile( who );
    uilist ui;
    ui.title = string_format( _( "Promises to %s" ), who.get_name() );
    for( const record &r : records ) {
        if( r.belongs( who ) && r.valid() ) {
            ui.addentry( r.id, r.valid() && !r.full(), MENU_AUTOASSIGN,
                         r.status() + " — " + r.terms.description() );
        }
    }
    ui.query();
    for( const record &r : records ) {
        if( r.id == ui.ret && r.belongs( who ) && !r.full() && r.valid() &&
            query_yn( _( "Hand over the remaining goods to %1$s from your belongings or accessible cargo?\n%2$s" ),
                      who.get_name(), r.terms.description() ) ) {
            return deliver( who, r.id );
        }
    }
    return {};
}

std::string context( const npc &who, const std::string &line, bool local, bool recruitment )
{
    std::ostringstream result;
    size_t included = 0;
    for( auto i = records.rbegin(); i != records.rend(); ++i ) {
        if( !i->belongs( who ) || !i->valid() || ( i->full() && included >= 3 ) ) {
            continue;
        }
        ++included;
        result << "\nYour delivery agreement: " << i->status() << ". ";
        if( local ) {
            result << i->terms.description();
        } else {
            if( i->terms.goods.item == itype_id( "coat_winter" ) ) {
                result << "Puffer jacket, quantity " << i->terms.goods.amount << ". ";
            }
            // Hosted context gets a game fact, never private wording or a local content name.
            result << "Deadline " << to_string( i->terms.due ) << ".";
        }
    }
    // A companion check-in requests facts only. Its reply parser has no
    // personal promise actions, including the in-person read command.
    if( line.empty() ) {
        return result.str();
    }
    if( const auto terms = parse( who, line ) ) {
        if( !terms->conditional && !recruitment ) {
            if( terms->replaces ) {
                result << "\nThey want to change the existing delivery. You may refuse. "
                       "The earlier terms stand until both parties confirm.";
            }
            result << "\nThey offered a delivery. If you want it, ask briefly to confirm and append "
                   "|promise|give|I1|D2. Nothing is agreed or delivered yet. "
                   "If you need clarification or decline, use no suffix.";
        } else if( terms->conditional ) {
            result << "\nThe delivery depends on joining them. Consider the invitation only. "
                   "Do not agree to it or announce a decision. Use the recruitment suffix.";
        }
    }
    if( included > 0 ) {
        result << "\nTo check what they owe, append |read|promise. Speech alone cannot settle it.";
        if( release_request( who, line ) ) {
            result << "\nThey explicitly ask you to waive the one open delivery. Only if you freely "
                   "agree to let them off, ask for confirmation and append |promise|release|P1. "
                   "If you refuse or have reservations, leave the agreement alone and use no suffix.";
        }
    }
    return result.str();
}

void clear()
{
    records.clear();
    first_due.reset();
}

void serialize( JsonOut &json )
{
    json.write( records );
}

void deserialize( const JsonValue &json )
{
    clear();
    json.read( records );
    for( const record &r : records ) {
        schedule( r );
    }
}
} // namespace npc_promises
