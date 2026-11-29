#include "radio_meeting.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <map>
#include <utility>

#include "avatar.h"
#include "calendar.h"
#include "dialogue_chatbin.h"
#include "item.h"
#include "item_factory.h"
#include "json.h"
#include "mission.h"
#include "npc.h"
#include "overmapbuffer.h"
#include "point.h"
#include "radio_contacts.h"
#include "simple_pathfinding.h"
#include "spoken_quantity.h"
#include "string_formatter.h"
#include "translations.h"
#include "vitamin.h"

namespace
{
const mission_type_id mission_radio_meeting( "MISSION_RADIO_MEETING" );
const itype_id clean_water( "water_clean" );
const itype_id spring_water( "water_spring" );
const itype_id mineral_water( "water_mineral" );

std::string_view trim_view( std::string_view text )
{
    const size_t first = text.find_first_not_of( " \t\n\r" );
    return first == std::string_view::npos ? std::string_view{} :
           text.substr( first, text.find_last_not_of( " \t\n\r" ) - first + 1 );
}

std::string item_words( std::string_view text )
{
    std::string result;
    for( unsigned char ch : trim_view( text ) ) {
        if( std::isspace( ch ) || ch == '-' || ch == '_' ) {
            if( !result.empty() && result.back() != ' ' ) {
                result += ' ';
            }
        } else {
            result += static_cast<char>( std::tolower( ch ) );
        }
    }
    return std::string( trim_view( result ) );
}

// Permit one typo, including swapped adjacent letters. Ties stay unresolved.
bool one_typo( std::string_view a, std::string_view b )
{
    if( a.size() < 4 || b.size() < 4 ) {
        return false;
    }
    if( a.size() > b.size() ) {
        std::swap( a, b );
    }
    if( b.size() - a.size() > 1 ) {
        return false;
    }
    const auto difference = std::mismatch( a.begin(), a.end(), b.begin(), b.end() );
    const size_t at = difference.first - a.begin();
    if( a.size() < b.size() ) {
        return a.substr( at ) == b.substr( at + 1 );
    }
    return at < a.size() && ( a.substr( at + 1 ) == b.substr( at + 1 ) ||
                             ( at + 1 < a.size() && a[at] == b[at + 1] &&
                               a[at + 1] == b[at] && a.substr( at + 2 ) == b.substr( at + 2 ) ) );
}

std::optional<itype_id> resolve_item( const std::string &words )
{
    static const std::map<std::string, itype_id> aliases = {
        { "egg", itype_id( "egg_chicken" ) }, { "eggs", itype_id( "egg_chicken" ) },
        { "water", clean_water }, { "drinking water", clean_water },
        { "clean water", clean_water }, { "clean drinking water", clean_water },
        { "potable water", clean_water }, { "spring water", spring_water },
        { "mineral water", mineral_water }, { "antibiotic", itype_id( "antibiotics" ) },
        { "antibiotics", itype_id( "antibiotics" ) },
        { "bandage", itype_id( "bandages" ) }, { "bandages", itype_id( "bandages" ) },
        { "tin of peaches", itype_id( "can_peach" ) }, { "tins of peaches", itype_id( "can_peach" ) }
    };
    if( const auto alias = aliases.find( words ); alias != aliases.end() ) {
        return alias->second.is_valid() && !item_is_blacklisted( alias->second ) ?
               std::optional<itype_id>( alias->second ) : std::nullopt;
    }
    std::optional<itype_id> exact;
    std::optional<itype_id> near;
    bool exact_tie = false;
    bool near_tie = false;
    const auto add_match = []( std::optional<itype_id> & match, bool &tie, const itype_id &id ) {
        tie |= match && *match != id;
        match = id;
    };
    for( const itype *type : item_controller->all() ) {
        if( item_is_blacklisted( type->id ) ) {
            continue;
        }
        const std::string single = item_words( type->nname( 1 ) );
        const std::string plural = item_words( type->nname( 2 ) );
        if( words == single || words == plural || words == item_words( type->id.str() ) ) {
            add_match( exact, exact_tie, type->id );
        } else if( one_typo( words, single ) || one_typo( words, plural ) ) {
            add_match( near, near_tie, type->id );
        }
    }
    for( const auto &[alias, id] : aliases ) {
        if( one_typo( words, alias ) && id.is_valid() && !item_is_blacklisted( id ) ) {
            add_match( near, near_tie, id );
        }
    }
    return exact ? ( exact_tie ? std::nullopt : exact ) : ( near_tie ? std::nullopt : near );
}

// Parse into integer game units directly, so fractions never round or overflow.
std::optional<int> parse_amount( std::string_view text, int decimal_places )
{
    const auto dot = text.find( '.' );
    const std::string_view whole = text.substr( 0, dot );
    int amount = parse_spoken_count_word( text );
    if( amount == 0 ) {
        if( whole.empty() || whole.front() < '0' || whole.front() > '9' ) {
            return std::nullopt;
        }
        const auto result = std::from_chars( whole.data(), whole.data() + whole.size(), amount );
        if( result.ec != std::errc() || result.ptr != whole.data() + whole.size() ) {
            return std::nullopt;
        }
    }
    if( dot != std::string_view::npos && dot + 1 == text.size() ) {
        return std::nullopt;
    }
    std::string_view fraction = dot == std::string_view::npos ? std::string_view{} :
                                text.substr( dot + 1 );
    while( !fraction.empty() && fraction.back() == '0' ) {
        fraction.remove_suffix( 1 );
    }
    if( fraction.size() > static_cast<size_t>( decimal_places ) ) {
        return std::nullopt;
    }
    for( int i = 0; i < decimal_places; ++i ) {
        const char digit = static_cast<size_t>( i ) < fraction.size() ? fraction[i] : '0';
        if( digit < '0' || digit > '9' || amount > ( std::numeric_limits<int>::max() -
                ( digit - '0' ) ) / 10 ) {
            return std::nullopt;
        }
        amount = amount * 10 + ( digit - '0' );
    }
    return amount > 0 ? std::optional<int>( amount ) : std::nullopt;
}

std::optional<radio_meeting::term> parse_term( std::string_view wording )
{
    const size_t space = wording.find_first_of( " \t" );
    if( space == std::string_view::npos || wording.size() > 200 ) {
        return std::nullopt;
    }
    const std::string_view number = wording.substr( 0, space );
    const std::string words = item_words( wording.substr( space + 1 ) );
    std::string_view name = words;
    if( !name.empty() && name.back() == '.' ) {
        name.remove_suffix( 1 );
    }
    bool milliliters = false;
    bool explicit_unit = false;
    for( std::string_view unit : { "milliliters ", "millilitres ", "milliliter ", "millilitre ", "ml ",
                                   "liters ", "litres ", "liter ", "litre ", "l " } ) {
        if( name.substr( 0, unit.size() ) == unit ) {
            explicit_unit = true;
            milliliters = unit.front() == 'm';
            name.remove_prefix( unit.size() );
            if( name.substr( 0, 3 ) == "of " ) {
                name.remove_prefix( 3 );
            }
            break;
        }
    }
    const auto id = resolve_item( std::string( name ) );
    if( !id ) {
        return std::nullopt;
    }
    const bool water = *id == clean_water || *id == spring_water || *id == mineral_water;
    if( explicit_unit && !water ) {
        return std::nullopt;
    }
    const auto amount = parse_amount( number, water && !milliliters ? 3 : 0 );
    if( !amount ) {
        return std::nullopt;
    }
    radio_meeting::term result{ *id, *amount, 0, 0, std::string( wording ) };
    if( water ) {
        result.amount = 0;
        result.water_ml = *amount;
    } else {
        const item reference( *id, calendar::turn );
        if( reference.is_food() ) {
            const int kcal = default_character_compute_effective_nutrients( reference ).kcal();
            if( kcal > 0 ) {
                if( *amount > std::numeric_limits<int>::max() / kcal ) {
                    return std::nullopt;
                }
                result.food_kcal = *amount * kcal;
            }
        }
    }
    return result;
}
} // namespace

std::optional<std::vector<radio_meeting::term>> radio_meeting::parse_goods( std::string_view fields )
{
    fields = trim_view( fields );
    std::vector<term> result;
    if( fields.empty() ) {
        return result;
    }
    if( fields.front() != ';' || fields.find_first_of( "|\r\n`" ) != std::string_view::npos ) {
        return std::nullopt;
    }
    do {
        fields.remove_prefix( 1 );
        const size_t next = fields.find( ';' );
        auto line = parse_term( trim_view( fields.substr( 0, next ) ) );
        if( !line ) {
            return std::nullopt;
        }
        result.push_back( std::move( *line ) );
        if( next == std::string_view::npos ) {
            return result;
        }
        fields.remove_prefix( next );
    } while( !fields.empty() );
    return std::nullopt;
}

std::string radio_meeting::update_offer( radio_contacts::checked_reply reply,
                                        std::optional<offer> &pending )
{
    if( reply.attempted_offer ) {
        pending.reset();
    }
    if( reply.meeting_tile ) {
        if( auto goods = parse_goods( reply.goods ) ) {
            pending = offer{ tripoint_abs_omt( *reply.meeting_tile, 0 ), tripoint_abs_omt::invalid,
                             reply.speech, std::move( reply.caller_reference ), std::move( *goods ), {} };
        } else {
            reply.speech += '\n';
            reply.speech += _( "Can you confirm exactly what you'd bring and how much?" );
        }
    }
    return std::move( reply.speech );
}

std::string radio_meeting::offer::describe_goods() const
{
    if( goods.empty() ) {
        return _( "Bring nothing." );
    }
    std::string text;
    for( const term &line : goods ) {
        if( !text.empty() ) {
            text += '\n';
        }
        if( line.water_ml ) {
            text += line.water_ml % 1000 == 0 ?
                    string_format( _( "Bring %d L of drinking water (requested: %s)." ),
                                   line.water_ml / 1000, line.wording ) :
                    string_format( _( "Bring %d mL of drinking water (requested: %s)." ),
                                   line.water_ml, line.wording );
        } else if( line.food_kcal ) {
            text += string_format( _( "Bring at least %d kcal of edible food (requested: %s)." ),
                                   line.food_kcal, line.wording );
        } else {
            text += string_format( _( "Bring %d × %s (requested: %s)." ), line.amount,
                                   line.item.is_valid() ? line.item->nname( line.amount ) : line.item.str(),
                                   line.wording );
        }
    }
    return text;
}

std::string radio_meeting::offer::describe_exchange() const
{
    std::string text;
    if( !caller_reference.empty() ) {
        text = string_format( _( "You said: “%s”" ), caller_reference ) + '\n';
    }
    return text + string_format( _( "On the radio: “%s”" ), transmission );
}

std::string radio_meeting::offer::describe_transcript() const
{
    if( transcript.empty() ) {
        return describe_exchange();
    }
    std::string text;
    for( const transcript_line &line : transcript ) {
        if( !text.empty() ) {
            text += "\n\n";
        }
        text += string_format( line.from_player ? _( "You: %s" ) : _( "Voice: %s" ), line.text );
    }
    return text;
}

void radio_meeting::transcript_line::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "text", text );
    json.member( "from_player", from_player );
    json.end_object();
}

void radio_meeting::transcript_line::deserialize( const JsonObject &json )
{
    json.read( "text", text );
    json.read( "from_player", from_player );
}

void radio_meeting::term::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "item", item );
    json.member( "amount", amount );
    json.member( "water_ml", water_ml );
    json.member( "food_kcal", food_kcal );
    json.member( "wording", wording );
    json.end_object();
}

void radio_meeting::term::deserialize( const JsonObject &json )
{
    json.read( "item", item );
    json.read( "amount", amount );
    json.read( "water_ml", water_ml );
    json.read( "food_kcal", food_kcal );
    json.read( "wording", wording );
}

void radio_meeting::offer::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "landmark", landmark );
    json.member( "waiting_tile", waiting_tile );
    json.member( "transmission", transmission );
    json.member( "caller_reference", caller_reference );
    json.member( "goods", goods );
    if( !transcript.empty() ) {
        json.member( "transcript", transcript );
    }
    json.end_object();
}

void radio_meeting::offer::deserialize( const JsonObject &json )
{
    json.read( "landmark", landmark );
    json.read( "waiting_tile", waiting_tile );
    json.read( "transmission", transmission );
    json.read( "caller_reference", caller_reference );
    json.read( "goods", goods );
    json.read( "transcript", transcript );
}

radio_meeting::acceptance radio_meeting::accept( avatar &player,
        const radio_contacts::human_contact &contact, const character_id &speaker_id,
        int channel, offer proposal )
{
    if( !player.getID().is_valid() || !speaker_id.is_valid() || proposal.landmark.is_invalid() ) {
        return acceptance::unavailable;
    }
    npc *speaker = radio_contacts::find_speaker( contact, player.pos_abs_omt(), channel, speaker_id );
    if( !speaker || speaker->is_player_ally() ||
        speaker->pos_abs_omt().z() != proposal.landmark.z() || !mission_radio_meeting.is_valid() ) {
        return acceptance::unavailable;
    }
    mission *existing = nullptr;
    for( mission *active : player.get_active_missions() ) {
        if( active->get_npc_id() == speaker_id && active->get_radio_meeting() ) {
            existing = active;
            break;
        }
    }
    if( existing ) {
        const offer &current = *existing->get_radio_meeting();
        const bool same_goods = std::equal( current.goods.begin(), current.goods.end(),
        proposal.goods.begin(), proposal.goods.end(), []( const term & lhs, const term & rhs ) {
            return lhs.item == rhs.item && lhs.amount == rhs.amount &&
                   lhs.food_kcal == rhs.food_kcal && lhs.water_ml == rhs.water_ml;
        } );
        if( current.landmark == proposal.landmark && same_goods ) {
            return acceptance::agreed;
        }
    }

    const tripoint_abs_omt source = speaker->pos_abs_omt();
    proposal.waiting_tile = tripoint_abs_omt::invalid;
    std::vector<tripoint_abs_omt> route;
    bool found_long_route = false;
    const auto avoid = [&]( const tripoint_abs_omt &point ) {
        return point != source && !overmap_buffer.is_safe( point );
    };
    const auto try_waiting_tile = [&]( const tripoint_abs_omt &point ) {
        if( !overmap_buffer.is_safe( point ) ) {
            return false;
        }
        if( source != point ) {
            route = overmap_buffer.get_travel_path( source, point, overmap_path_params::for_npc(),
                    {}, avoid ).points;
            if( route.empty() ) {
                return false;
            }
            // The native path includes its source tile as well as every step.
            if( route.size() > radio_contacts::radio_range_omt + 1 ) {
                found_long_route = true;
                route.clear();
                return false;
            }
        }
        proposal.waiting_tile = point;
        return true;
    };
    if( !try_waiting_tile( proposal.landmark ) && !found_long_route ) {
        for( const tripoint &offset : eight_horizontal_neighbors ) {
            if( try_waiting_tile( proposal.landmark + offset ) ) {
                break;
            }
        }
    }
    if( proposal.waiting_tile.is_invalid() ) {
        return found_long_route ? acceptance::too_far : acceptance::unavailable;
    }

    mission *quest = existing ? existing : mission::reserve_new( mission_radio_meeting, speaker_id );
    const tripoint_abs_omt waiting_tile = proposal.waiting_tile;
    quest->set_radio_meeting( std::move( proposal ) );
    if( !existing ) {
        quest->assign( player );
        speaker->chatbin.missions_assigned.push_back( quest );
    }
    speaker->goal = waiting_tile;
    speaker->omt_path = std::move( route );
    speaker->set_mission( NPC_MISSION_TRAVELLING );
    speaker->guard_pos.reset();
    speaker->set_attitude( NPCATT_NULL );
    if( waiting_tile == source ) {
        speaker->reach_omt_destination();
    }
    return acceptance::agreed;
}
