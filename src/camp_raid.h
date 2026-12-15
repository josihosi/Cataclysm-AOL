#pragma once
#ifndef CATA_SRC_CAMP_RAID_H
#define CATA_SRC_CAMP_RAID_H

#include <vector>

#include "coordinates.h"

class JsonObject;
class JsonOut;
class basecamp;
class npc;

namespace camp_raid
{
enum class threat { bandits, cannibals, migos };
enum class action { native, wait, withdraw, resolve };

// Lives on one hostile operation, including across saves and changes of simulation owner.
// The deadline is world time. Inactive expedition clocks must not extend it.
struct response {
    tripoint_abs_omt center = tripoint_abs_omt::invalid;
    int watch_started = -1;
    int deadline = -1;

    bool pending() const {
        return deadline > 0;
    }
    void serialize( JsonOut &json ) const;
    void deserialize( const JsonObject &data );
};

basecamp *target( const tripoint_abs_omt &place );
action observe( response &alarm, basecamp *camp, threat kind, const tripoint_abs_omt &approach,
                int now, bool local );

struct aftermath {
    int stolen_value = 0;
    bool fought = false;
};

aftermath raid( basecamp &camp, threat kind, const std::vector<npc *> &attackers );
void abduct( basecamp &camp, int attackers, const tripoint_abs_omt &tower );
} // namespace camp_raid

#endif // CATA_SRC_CAMP_RAID_H
