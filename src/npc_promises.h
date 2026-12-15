#pragma once
#ifndef CATA_SRC_NPC_PROMISES_H
#define CATA_SRC_NPC_PROMISES_H

#include <optional>
#include <string>
#include <vector>

#include "calendar.h"
#include "character_id.h"
#include "radio_meeting.h"

class JsonOut;
class JsonValue;
class item;
class npc;

namespace npc_promises
{
struct offer {
    character_id player;
    character_id recipient;
    radio_meeting::term goods;
    time_point due;
    bool conditional = false;
    int replaces = 0;
    std::string description() const;
    std::string review() const;
};

std::optional<offer> parse( const npc &who, const std::string &line );
bool agree( npc &who, const offer &terms );
void process();
void release( const npc &who );
std::optional<int> release_request( const npc &who, const std::string &line );
bool forgive( npc &who, int id );
std::string journal();
std::string summary( const npc &who );
void reconcile( npc &who );
bool has_records( const npc &who );
std::string manage( npc &who );
std::string context( const npc &who, const std::string &line, bool local, bool recruitment );
std::string deliver( npc &who, int id );
void given_for_use( npc &who, const item &goods, int count = 1 );
int unit_credit( const npc &who, const item &goods, const radio_meeting::term &terms );
int handover( npc &who, const radio_meeting::term &goods );
void clear();
void serialize( JsonOut &json );
void deserialize( const JsonValue &json );
} // namespace npc_promises

#endif // CATA_SRC_NPC_PROMISES_H
