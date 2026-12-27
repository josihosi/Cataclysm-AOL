#pragma once
#ifndef CATA_TESTS_NPC_LAB_TRACE_H
#define CATA_TESTS_NPC_LAB_TRACE_H

#include <string>
#include <string_view>

#include "json_loader.h"

// The shared native channel may prepend its canonical semantic envelope to
// administrative rows. Unknown envelopes and malformed JSON still fail parsing.
inline JsonValue native_trace_value( std::string_view line )
{
    constexpr std::string_view prefix = "openclaw_harness_semantic_step: ";
    if( line.substr( 0, prefix.size() ) == prefix ) {
        line.remove_prefix( prefix.size() );
    }
    return json_loader::from_string( std::string( line ) );
}

// Select only runtime IDs from the current fixture in an opt-in native journal.
class npc_lab_trace
{
    public:
        explicit npc_lab_trace( const std::string &ids );
        ~npc_lab_trace();
        npc_lab_trace( const npc_lab_trace & ) = delete;
        npc_lab_trace &operator=( const npc_lab_trace & ) = delete;
        const bool enabled;
    private:
        static constexpr const char *selector = "OPENCLAW_HARNESS_DECISION_TRACE_NPC_IDS";
};

#endif // CATA_TESTS_NPC_LAB_TRACE_H
