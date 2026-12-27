#pragma once
#ifndef CATA_SRC_NPC_COMBAT_PROBE_H
#define CATA_SRC_NPC_COMBAT_PROBE_H

// Optional, synchronous counters. Count work at its owner, including failures,
// without making a second query or retaining any gameplay state.
namespace npc_combat_probe
{
struct counts {
    int routes = 0;
    int expanded = 0;
    int assessments = 0;
    int contenders = 0;
    int attacks = 0;
    int decisions = 0;
    int unpaid = 0;
    int approach = 0;
    int reused = 0;
    int deferred = 0;
    int rays = 0;
    int cells = 0;
    int personal_routes = 0;
    int positions = 0;
    int claims = 0;
    int searches = 0;
};

inline thread_local counts *active = nullptr;

class scope
{
    public:
        explicit scope( counts *sink );
        ~scope();
        scope( const scope & ) = delete;
        scope &operator=( const scope & ) = delete;
    private:
        counts *previous;
};
} // namespace npc_combat_probe

#endif // CATA_SRC_NPC_COMBAT_PROBE_H
