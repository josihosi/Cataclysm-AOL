#include "radio_memory.h"

#include <algorithm>
#include <map>
#include <utility>

#include "calendar.h"
#include "json.h"
#include "radio_contacts.h"
#include "string_formatter.h"
#include "translations.h"

namespace radio_memory
{
namespace
{

constexpr std::size_t compact_at_bytes = 3200;
constexpr std::size_t recent_after_compaction_bytes = 1400;
constexpr std::size_t max_raw_bytes = 8000;

struct conversation {
    uint64_t through = 0;
    uint64_t next_sequence = 1;
    std::string recap;
    std::vector<turn> turns;
    std::map<std::string, std::string> names;
    time_point last_reply = calendar::before_time_starts;
    int last_channel = 0;

    void serialize( JsonOut &json ) const {
        json.start_object();
        json.member( "through", through );
        json.member( "next_sequence", next_sequence );
        json.member( "recap", recap );
        json.member( "turns", turns );
        if( !names.empty() ) {
            json.member( "names", names );
        }
        if( last_channel > 0 ) {
            json.member( "last_reply", last_reply );
            json.member( "last_channel", last_channel );
        }
        json.end_object();
    }

    void deserialize( const JsonValue &json ) {
        const JsonObject entry = json.get_object();
        entry.read( "through", through );
        entry.read( "next_sequence", next_sequence );
        entry.read( "recap", recap );
        entry.read( "turns", turns );
        entry.read( "names", names );
        entry.read( "last_reply", last_reply );
        entry.read( "last_channel", last_channel );
    }
};

std::map<std::string, conversation> conversations;
uint64_t world_revision = 0;

std::size_t turn_bytes( const turn &line )
{
    // Include room for a speaker label even when the transmission is one character.
    return line.text.size() + line.air.speaker_name.size() + line.air.addressee_name.size() + 12;
}

} // namespace

void turn::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "sequence", sequence );
    json.member( "from_player", from_player );
    json.member( "text", text );
    if( meeting_event ) {
        json.member( "meeting_event", true );
    }
    if( !air.speaker.empty() ) {
        json.member( "speaker", air.speaker );
        json.member( "addressee", air.addressee );
        json.member( "speaker_name", air.speaker_name );
        json.member( "addressee_name", air.addressee_name );
    }
    json.end_object();
}

void turn::deserialize( const JsonValue &json )
{
    const JsonObject line = json.get_object();
    line.read( "sequence", sequence );
    line.read( "from_player", from_player );
    line.read( "text", text );
    line.read( "meeting_event", meeting_event );
    line.read( "speaker", air.speaker );
    line.read( "addressee", air.addressee );
    line.read( "speaker_name", air.speaker_name );
    line.read( "addressee_name", air.addressee_name );
}

std::string key_for( const radio_contacts::human_contact &contact, character_id caller )
{
    if( !caller.is_valid() ) {
        return {};
    }
    const std::string prefix = std::to_string( caller.get_value() ) + ':';
    if( contact.role == radio_contacts::human_role::traveler ) {
        return contact.traveler.is_valid() ? prefix + "npc:" +
               std::to_string( contact.traveler.get_value() ) : "";
    }
    return contact.site_id.empty() ? "" : prefix + "camp:" + contact.site_id;
}

static void append_line( const std::string &key, bool from_player, const std::string &text,
                         int channel, bool meeting_event, const air_identity &air = {} )
{
    const bool answered = !from_player && ( air.speaker.empty() || air.speaker == key ) &&
                          channel >= 1 && channel <= radio_contacts::channel_count;
    const bool fits = text.size() + air.speaker_name.size() + air.addressee_name.size() <= max_raw_bytes - 12;
    if( key.empty() || text.empty() || ( !fits && !answered ) ) {
        return;
    }
    conversation &record = conversations[key];
    if( answered ) {
        record.last_reply = calendar::turn;
        record.last_channel = channel;
    }
    if( !fits ) {
        return;
    }
    record.turns.push_back( { record.next_sequence++, from_player, text, meeting_event, air } );
    std::size_t bytes = 0;
    auto keep = record.turns.end();
    while( keep != record.turns.begin() && bytes + turn_bytes( *( keep - 1 ) ) <= max_raw_bytes ) {
        bytes += turn_bytes( *--keep );
    }
    record.turns.erase( record.turns.begin(), keep );
}

void append( const std::string &key, bool from_player, const std::string &text, int channel )
{
    append_line( key, from_player, text, channel, false );
}

void append_heard( const std::string &key, const air_identity &air, const std::string &text,
                   int channel )
{
    append_line( key, air.speaker == "player", text, channel, false, air );
    if( !key.empty() && !air.speaker.empty() && !air.speaker_name.empty() ) {
        conversations[key].names[air.speaker] = air.speaker_name;
    }
}

std::string known_name( const std::string &listener, const std::string &identity )
{
    const auto heard = conversations.find( listener );
    if( heard == conversations.end() ) {
        return {};
    }
    const auto name = heard->second.names.find( identity );
    return name == heard->second.names.end() ? std::string() : name->second;
}

std::string heard_line( const turn &line )
{
    if( line.air.speaker.empty() ) {
        return std::string( line.from_player ? "Caller: " : "Radio contact: " ) + line.text;
    }
    std::string label = line.air.speaker_name.empty() ?
                        ( line.from_player ? "Caller" : "Unknown voice" ) : line.air.speaker_name;
    if( !line.air.addressee_name.empty() ) {
        label += " to " + line.air.addressee_name;
    } else if( line.air.addressee == "player" ) {
        label += " to the caller";
    }
    return label + ": " + line.text;
}

void append_meeting_event( const std::string &key, const std::string &text )
{
    append_line( key, false, text, 0, true );
}

std::string last_spoke( const std::string &key, int channel )
{
    const auto found = conversations.find( key );
    if( found == conversations.end() ) {
        return {};
    }
    const conversation &record = found->second;
    if( record.last_channel < 1 || record.last_reply == calendar::before_time_starts ||
        record.last_reply > calendar::turn ) {
        return {};
    }
    const time_duration elapsed = calendar::turn - record.last_reply;
    const std::string age = elapsed < 1_minutes ? _( "just now" ) :
                            string_format( _( "%s ago" ), to_string_clipped( elapsed ) );
    return record.last_channel == channel ? string_format( _( "Last spoke %s." ), age ) :
           string_format( _( "Last spoke %1$s on channel %2$d." ), age, record.last_channel );
}

context prepare( const std::string &key )
{
    const auto found = conversations.find( key );
    if( found == conversations.end() ) {
        return {};
    }
    const conversation &record = found->second;
    std::size_t bytes = 0;
    auto split = record.turns.end();
    for( auto line = record.turns.rbegin(); line != record.turns.rend(); ++line ) {
        bytes += turn_bytes( *line );
        if( bytes <= recent_after_compaction_bytes ) {
            split = line.base() - 1;
        }
    }
    context result;
    result.recap = record.recap;
    if( bytes <= compact_at_bytes ) {
        result.recent = record.turns;
        return result;
    }
    while( split != record.turns.end() && !split->from_player && !split->meeting_event &&
           ( split->air.speaker.empty() || split->air.speaker == key ) ) {
        ++split;
    }
    result.recent.assign( split, record.turns.end() );
    if( split != record.turns.begin() ) {
        std::string lines;
        for( auto line = record.turns.begin(); line != split; ++line ) {
            lines += ( line->meeting_event ? "Meeting event: " + line->text : heard_line( *line ) ) + '\n';
        }
        result.compact = compaction{ key, world_revision, record.through, record.turns.front().sequence,
                                    ( split - 1 )->sequence, std::move( lines ) };
    }
    return result;
}

bool valid_recap( const std::string &recap )
{
    return recap.size() <= recap_bytes && recap.find_first_not_of( " \t\r\n" ) != std::string::npos;
}

void apply( update correction )
{
    const compaction &source = correction.source;
    const auto found = conversations.find( source.key );
    if( source.world_revision != world_revision || found == conversations.end() ||
        !valid_recap( correction.recap ) ) {
        return;
    }
    conversation &record = found->second;
    if( record.through != source.previous_through || record.turns.empty() ||
        record.turns.front().sequence != source.first ) {
        return;
    }
    const auto last = std::find_if( record.turns.begin(), record.turns.end(), [&]( const turn &line ) {
        return line.sequence == source.through;
    } );
    if( last == record.turns.end() ) {
        return;
    }
    record.recap = std::move( correction.recap );
    record.through = source.through;
    record.turns.erase( record.turns.begin(), last + 1 );
}

void clear()
{
    ++world_revision;
    conversations.clear();
}

void serialize( JsonOut &json )
{
    json.write( conversations );
}

void deserialize( const JsonValue &json )
{
    json.read( conversations );
}
} // namespace radio_memory
