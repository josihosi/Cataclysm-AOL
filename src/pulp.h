#pragma once
#ifndef CATA_SRC_PULP_H
#define CATA_SRC_PULP_H

class Character;
class item;

// Autonomous selection cannot accept an interactive exception for a long job.
bool can_auto_pulp( const Character &who, const item &corpse );

#endif // CATA_SRC_PULP_H
