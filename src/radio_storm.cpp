#include "radio_storm.h"

#include <array>
#include <cmath>
#include <limits>
#include <string>

#include "avatar.h"
#include "character.h"
#include "dialogue.h"
#include "effect_on_condition.h"
#include "global_vars.h"
#include "radio_contacts.h"
#include "rng.h"
#include "talker.h"
#include "text_snippets.h"
#include "translations.h"

namespace radio_storm
{
namespace
{
const std::string instance_key = "radio_storm_exchange_instance";
const std::string sequence_key = "radio_storm_exchange_sequence";
const std::string stage_key = "radio_storm_exchange_stage";
const flag_id flag_portal_proof( "PORTAL_PROOF" );
const effect_on_condition_id radio_ending( "EOC_PORTAL_STORM_RADIO_ENDING" );

constexpr std::array<const char *, 3> sequence_ids = { "alone", "body", "tomorrow" };

int number( const diag_value &value, int fallback )
{
    if( !value.is_dbl() ) {
        return fallback;
    }
    const double n = value.dbl();
    if( !std::isfinite( n ) || n < 0 || n > std::numeric_limits<int>::max() ) {
        return fallback;
    }
    return static_cast<int>( n );
}

std::string transmission_key( std::size_t index )
{
    return "radio_storm_exchange_send_" + std::to_string( index );
}

std::string line( const std::string &id )
{
    return SNIPPET.get_snippet_by_id( snippet_id( id ) ).value_or( translation() ).translated();
}
} // namespace

std::optional<signal> audible_signal( const Character &listener, const tripoint_abs_omt &source )
{
    const auto &globals = get_globals();
    const diag_value &active = globals.get_global_value( "cause_portal_storm" );
    const diag_value &center = globals.get_global_value( "portal_storm_center" );
    if( number( active, 0 ) != 1 || !center.is_tripoint() || listener.worn_with_flag( flag_portal_proof ) ||
        square_dist( source.xy(), project_to<coords::omt>( center.tripoint() ).xy() ) >
        radio_contacts::radio_range_omt ) {
        return std::nullopt;
    }
    // An older save can already have an active storm without a recorded start.
    const int instance = number( globals.get_global_value( "portal_storm_radio_start" ), 0 );
    const unsigned int channel_seed = static_cast<unsigned int>( instance ) * 2654435761U;
    return signal{ instance, static_cast<int>( ( channel_seed >> 16 ) % radio_contacts::channel_count ) + 1 };
}

std::optional<exchange> resume( const avatar &player, int channel )
{
    const auto signal = audible_signal( player, player.pos_abs_omt() );
    if( !signal || signal->channel != channel ||
        signal->instance != number( player.get_value( instance_key ), -1 ) ) {
        return std::nullopt;
    }
    const int sequence = number( player.get_value( sequence_key ), -1 );
    const int stage = number( player.get_value( stage_key ), 0 );
    if( sequence < 0 || sequence >= static_cast<int>( sequence_ids.size() ) || stage < 1 || stage > 4 ) {
        return std::nullopt;
    }
    exchange call{ signal->instance, sequence, {} };
    for( int i = 0; i < stage; ++i ) {
        const auto &sent = player.get_value( transmission_key( i ) );
        if( !sent.is_str() || sent.str().empty() ) {
            return std::nullopt;
        }
        call.transmissions.push_back( sent.str() );
    }
    return call;
}

std::optional<exchange> transmit( avatar &player, int channel, int expected_instance,
                                  std::size_t heard_replies, const std::string &text )
{
    const auto signal = audible_signal( player, player.pos_abs_omt() );
    if( !signal || signal->channel != channel || signal->instance != expected_instance ||
        text.find_first_not_of( " \t\r\n" ) == std::string::npos ) {
        return std::nullopt;
    }
    auto call = resume( player, channel );
    if( !call ) {
        if( heard_replies != 0 ) {
            return std::nullopt;
        }
        call = exchange{ expected_instance, rng( 0, static_cast<int>( sequence_ids.size() ) - 1 ), {} };
    }
    if( call->transmissions.size() != heard_replies || heard_replies >= 4 ) {
        return std::nullopt;
    }
    call->transmissions.push_back( text );
    player.set_value( instance_key, call->instance );
    player.set_value( sequence_key, call->sequence );
    player.set_value( transmission_key( heard_replies ), text );
    player.set_value( stage_key, static_cast<int>( call->transmissions.size() ) );
    return call;
}

std::vector<std::string> reply_at( const exchange &call, std::size_t reply )
{
    if( reply >= call.transmissions.size() || reply >= 4 || call.sequence < 0 ||
        call.sequence >= static_cast<int>( sequence_ids.size() ) ) {
        return {};
    }
    if( reply == 0 ) {
        return { line( "radio_storm_opener" ) };
    }
    const std::string response = line( std::string( "radio_storm_" ) + sequence_ids[call.sequence] + '_' +
                                       std::to_string( reply + 1 ) );
    if( reply == 1 ) {
        return { call.transmissions.front(), response };
    }
    return { response };
}

std::string warning( std::size_t heard_replies )
{
    if( heard_replies == 2 ) {
        return line( "radio_storm_jaw" );
    }
    return heard_replies == 3 ? line( "radio_storm_voice" ) : std::string();
}

void break_contact( avatar &player, int instance )
{
    if( number( player.get_value( instance_key ), -1 ) != instance ) {
        return;
    }
    player.remove_value( instance_key );
    player.remove_value( sequence_key );
    player.remove_value( stage_key );
    for( std::size_t i = 0; i < 4; ++i ) {
        player.remove_value( transmission_key( i ) );
    }
}

bool resolve_ending( avatar &player, int instance )
{
    if( number( player.get_value( instance_key ), -1 ) != instance ||
        number( player.get_value( stage_key ), 0 ) != 4 ) {
        return false;
    }
    break_contact( player, instance );
    dialogue d( get_talker_for( player ), nullptr );
    return radio_ending->activate( d );
}
} // namespace radio_storm
