#pragma once
#ifndef CATA_SRC_RADIO_MEMORY_H
#define CATA_SRC_RADIO_MEMORY_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "character_id.h"

class JsonOut;
class JsonValue;

namespace radio_contacts
{
struct human_contact;
}

namespace radio_memory
{
inline constexpr std::size_t recap_bytes = 1000;

struct air_identity {
    std::string speaker;
    std::string addressee;
    std::string speaker_name;
    std::string addressee_name;
};

struct turn {
    uint64_t sequence = 0;
    bool from_player = false;
    std::string text;
    bool meeting_event = false;
    air_identity air;
    uint64_t event_id = 0;
    int observed_turn = 0;
    int frequency = 0;

    void serialize( JsonOut &json ) const;
    void deserialize( const JsonValue &json );
};

struct compaction {
    std::string key;
    uint64_t world_revision = 0;
    uint64_t previous_through = 0;
    uint64_t first = 0;
    uint64_t through = 0;
    std::string old_dialogue;
};

struct context {
    std::string recap;
    std::vector<turn> recent;
    std::optional<compaction> compact;
};

struct update {
    compaction source;
    std::string recap;
};

// Unqualified legacy transcripts have unknown provenance. They remain local.
std::string key_for( const radio_contacts::human_contact &contact, character_id caller,
                     bool local = true );
std::string personal_key( character_id caller, character_id listener, bool local );
std::string two_way_key( character_id caller, character_id listener, bool local );
uint64_t revision();
uint64_t publication();
// The same event may reach several listeners. Only their individual copies are readable.
void witness( const std::string &key, uint64_t event_id, const air_identity &speaker,
              const std::string &speech );
void identify_traveler( character_id caller, character_id traveler );
enum class audience { nearby, face_to_face, scanner, companion };
std::string recall( character_id caller, character_id listener, bool local, audience target );
void append( const std::string &key, bool from_player, const std::string &text, int channel = 0 );
void append_heard( const std::string &key, const air_identity &air, const std::string &text,
                   int channel, uint64_t event_id = 0 );
std::string known_name( const std::string &listener, const std::string &identity );
std::string heard_line( const turn &line );
void append_meeting_event( const std::string &key, const std::string &text );
std::string last_spoke( const std::string &key, int channel );
context prepare( const std::string &key );
bool valid_recap( const std::string &recap );
void apply( update correction );
void clear();
void serialize( JsonOut &json );
void deserialize( const JsonValue &json );
} // namespace radio_memory

#endif // CATA_SRC_RADIO_MEMORY_H
