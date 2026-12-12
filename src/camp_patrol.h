#pragma once
#ifndef CATA_SRC_CAMP_PATROL_H
#define CATA_SRC_CAMP_PATROL_H

#include "npc.h"
#include "player_activity.h"
#include "type_id.h"

// Closing a door behind a moving guard temporarily borrows the mission.
// An unrelated assignment can still own an order pending explicit release,
// but must not keep the worker on the current shift.
inline bool is_camp_patrol_duty( const npc &worker )
{
    static const activity_id ACT_CLOSE_TILE( "ACT_CLOSE_TILE" );
    const bool closing = worker.mission == NPC_MISSION_ACTIVITY &&
                         worker.activity.id() == ACT_CLOSE_TILE;
    const npc_mission duty = closing ? worker.get_previous_mission() : worker.mission;
    return duty == NPC_MISSION_GUARD || duty == NPC_MISSION_GUARD_PATROL;
}

#endif // CATA_SRC_CAMP_PATROL_H
